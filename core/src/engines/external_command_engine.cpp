#include "retopologizer/engines/external_command_engine.hpp"

#include "retopologizer/io/obj_io.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace retopo {
namespace {

namespace fs = std::filesystem;

std::string quoteArg(const std::string& arg)
{
#ifdef _WIN32
    if (arg.empty())
        return "\"\"";
    const bool needsQuotes = arg.find_first_of(" \t\"") != std::string::npos;
    if (!needsQuotes)
        return arg;
    std::string out = "\"";
    std::size_t backslashes = 0;
    for (char c : arg) {
        if (c == '\\') {
            ++backslashes;
        } else if (c == '"') {
            out.append(backslashes * 2 + 1, '\\');
            out.push_back('"');
            backslashes = 0;
        } else {
            out.append(backslashes, '\\');
            backslashes = 0;
            out.push_back(c);
        }
    }
    out.append(backslashes * 2, '\\');
    out.push_back('"');
    return out;
#else
    if (arg.empty())
        return "''";
    const bool safe = arg.find_first_of(" \t\n\"'\\$`!&|;<>*?()[]{}") == std::string::npos;
    if (safe)
        return arg;
    std::string out = "'";
    for (char c : arg) {
        if (c == '\'')
            out += "'\\''";
        else
            out.push_back(c);
    }
    out += "'";
    return out;
#endif
}

std::string replaceAll(std::string text, const std::string& from,
    const std::string& to)
{
    if (from.empty())
        return text;
    std::size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
    return text;
}

std::string expandToken(std::string token, const RemeshParams& params,
    const std::string& inputPath, const std::string& outputPath)
{
    token = replaceAll(token, "{input}", inputPath);
    token = replaceAll(token, "{output}", outputPath);
    token = replaceAll(token, "{quads}", std::to_string(std::max(4, params.targetQuads)));
    token = replaceAll(token, "{triangles}",
        std::to_string(std::max(8, params.targetQuads * 2)));
    {
        std::ostringstream s;
        s << params.edgeScaling;
        token = replaceAll(token, "{scale}", s.str());
    }
    {
        std::ostringstream s;
        s << params.adaptivity;
        token = replaceAll(token, "{adaptivity}", s.str());
    }
    return token;
}

fs::path makeTempDir()
{
    std::error_code ec;
    const fs::path base = fs::temp_directory_path(ec);
    const auto now = static_cast<long long>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const fs::path dir = (ec ? fs::path(".") : base)
        / ("retopologizer-" + std::to_string(now));
    fs::create_directories(dir, ec);
    return dir;
}

struct RunResult {
    int exitCode = -1;
    std::string output;
    bool started = false;
};

#ifdef _WIN32
RunResult runProcess(const std::string& exe, const std::vector<std::string>& args)
{
    RunResult result;

    std::string cmd = quoteArg(exe);
    for (const auto& arg : args)
        cmd += " " + quoteArg(arg);

    SECURITY_ATTRIBUTES sa {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) {
        result.output = "CreatePipe failed";
        return result;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi {};
    std::vector<char> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back('\0');
    const BOOL ok = CreateProcessA(nullptr, mutableCmd.data(), nullptr, nullptr,
        TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(writePipe);
    if (!ok) {
        CloseHandle(readPipe);
        result.output = "CreateProcess failed for: " + exe;
        return result;
    }
    result.started = true;

    char buffer[4096];
    DWORD read = 0;
    while (ReadFile(readPipe, buffer, sizeof(buffer) - 1, &read, nullptr) && read > 0) {
        buffer[read] = '\0';
        result.output.append(buffer, read);
        if (result.output.size() > 64 * 1024) {
            result.output.resize(64 * 1024);
            result.output += "\n... (truncated)\n";
            break;
        }
    }
    CloseHandle(readPipe);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    result.exitCode = static_cast<int>(code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return result;
}
#else
RunResult runProcess(const std::string& exe, const std::vector<std::string>& args)
{
    RunResult result;
    std::string cmd = quoteArg(exe);
    for (const auto& arg : args)
        cmd += " " + quoteArg(arg);
    cmd += " 2>&1";
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) {
        result.output = "popen failed";
        return result;
    }
    result.started = true;
    char buffer[4096];
    while (fgets(buffer, sizeof(buffer), pipe)) {
        result.output.append(buffer);
        if (result.output.size() > 64 * 1024) {
            result.output += "\n... (truncated)\n";
            break;
        }
    }
    const int status = pclose(pipe);
    if (WIFEXITED(status))
        result.exitCode = WEXITSTATUS(status);
    else
        result.exitCode = -1;
    return result;
}
#endif

bool hasExecutableExtension(const std::string& path)
{
    const std::string ext = fs::path(path).extension().string();
#ifdef _WIN32
    return ext == ".exe" || ext == ".cmd" || ext == ".bat";
#else
    return !ext.empty() || fs::exists(path);
#endif
}

} // namespace

ExternalCommandEngine::ExternalCommandEngine(std::string name,
    std::string executable, std::vector<std::string> argsTemplate)
    : m_name(std::move(name))
    , m_executable(std::move(executable))
    , m_argsTemplate(std::move(argsTemplate))
{
}

const char* ExternalCommandEngine::name() const
{
    return m_name.c_str();
}

RemeshResult ExternalCommandEngine::run(const Mesh& input, const RemeshParams& params,
    ProgressFn progress, void* tag)
{
    RemeshResult out;
    if (input.vertices.empty() || input.faces.empty()) {
        out.diagnostics = "Input mesh is empty.";
        return out;
    }
    if (m_executable.empty()) {
        out.diagnostics = "External engine executable is not configured.";
        return out;
    }

    const fs::path dir = makeTempDir();
    const fs::path inPath = dir / "input.obj";
    const fs::path outPath = dir / "output.obj";

    std::string error;
    if (!saveObj(inPath.string(), input, &error)) {
        out.diagnostics = "Failed to write temp input: " + error;
        std::error_code ec; fs::remove_all(dir, ec);
        return out;
    }

    std::vector<std::string> args;
    args.reserve(m_argsTemplate.size());
    for (const auto& token : m_argsTemplate)
        args.push_back(expandToken(token, params, inPath.string(), outPath.string()));

    if (progress)
        progress(tag, 0.05f, m_name.c_str());

    const RunResult run = runProcess(m_executable, args);

    if (progress)
        progress(tag, 0.9f, m_name.c_str());

    std::ostringstream diag;
    diag << m_name << " (" << m_executable << ")";
    if (!run.started) {
        diag << " failed to start\n" << run.output;
        out.diagnostics = diag.str();
        std::error_code ec; fs::remove_all(dir, ec);
        return out;
    }
    diag << " exit " << run.exitCode;

    if (run.exitCode != 0) {
        diag << "\n" << run.output;
        out.diagnostics = diag.str();
        std::error_code ec; fs::remove_all(dir, ec);
        return out;
    }

    Mesh mesh;
    if (!loadObj(outPath.string(), mesh, &error)) {
        diag << "\noutput could not be read: " << error;
        if (!run.output.empty())
            diag << "\n" << run.output;
        out.diagnostics = diag.str();
        std::error_code ec; fs::remove_all(dir, ec);
        return out;
    }

    out.mesh = std::move(mesh);
    out.ok = !out.mesh.faces.empty();
    if (!out.ok)
        diag << "\nengine produced no faces";
    if (!run.output.empty())
        diag << "\n" << run.output;
    out.diagnostics = diag.str();

    std::error_code ec;
    fs::remove_all(dir, ec);
    return out;
}

std::vector<std::string> instantMeshesDefaultArgs()
{
    // Common Instant Meshes CLI. Builds vary; --engine-args/--engine-path can
    // override when a user's binary expects different flags.
    return { "-o", "{output}", "-f", "{quads}", "-D", "-S", "2", "-C", "0", "{input}" };
}

std::string findEngineExecutable(const std::string& explicitPath,
    const std::vector<std::string>& names)
{
    std::error_code ec;
    if (!explicitPath.empty()) {
        const fs::path p = fs::u8path(explicitPath);
        if (fs::exists(p, ec))
            return p.string();
        return std::string();
    }

    // Next to the running executable.
#ifdef _WIN32
    {
        char buffer[MAX_PATH];
        const DWORD len = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
        if (len > 0 && len < MAX_PATH) {
            const fs::path base = fs::path(std::string(buffer, len)).parent_path();
            for (const auto& name : names) {
                const fs::path candidate = base / name;
                if (fs::exists(candidate, ec))
                    return candidate.string();
            }
        }
    }
#endif

    // PATH.
    const char* pathEnv = std::getenv("PATH");
    if (!pathEnv)
        return std::string();
    std::string pathList = pathEnv;
#ifdef _WIN32
    const char sep = ';';
#else
    const char sep = ':';
#endif
    std::size_t start = 0;
    while (start <= pathList.size()) {
        const std::size_t end = pathList.find(sep, start);
        const std::string dir = pathList.substr(start,
            end == std::string::npos ? std::string::npos : end - start);
        if (!dir.empty()) {
            for (const auto& name : names) {
                const fs::path candidate = fs::path(dir) / name;
                if (fs::exists(candidate, ec))
                    return candidate.string();
            }
        }
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    return std::string();
}

} // namespace retopo
