#include "mesh_view.hpp"

#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QVector>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {

const QColor kBackground(24, 26, 34);
const QColor kGrid(44, 48, 60);
const QColor kSourceEdge(150, 156, 172);
const QColor kResultEdge(96, 196, 255);
const QColor kVertexDot(230, 240, 255);
const QColor kPlaceholder(130, 136, 150);

} // namespace

MeshView::MeshView(QWidget* parent)
    : QWidget(parent)
{
    setMinimumSize(320, 240);
    setMouseTracking(false);
    setCursor(Qt::OpenHandCursor);
    setBackgroundRole(QPalette::Base);
    setAutoFillBackground(true);
}

void MeshView::setSource(const retopo::Mesh& mesh)
{
    m_source = mesh;
    m_hasSource = !mesh.empty();
    recomputeFrame();
    update();
}

void MeshView::setResult(const retopo::Mesh& mesh)
{
    m_result = mesh;
    m_hasResult = !mesh.empty();
    m_showResult = m_hasResult;
    recomputeFrame();
    update();
}

void MeshView::clearResult()
{
    m_result = retopo::Mesh {};
    m_hasResult = false;
    m_showResult = true;
    recomputeFrame();
    update();
}

void MeshView::clearAll()
{
    m_source = retopo::Mesh {};
    m_result = retopo::Mesh {};
    m_hasSource = false;
    m_hasResult = false;
    recomputeFrame();
    update();
}

void MeshView::setShowResult(bool show)
{
    m_showResult = show && m_hasResult;
    update();
}

void MeshView::resetView()
{
    m_yaw = 0.7;
    m_pitch = 0.42;
    m_zoom = 1.0;
    update();
}

const retopo::Mesh& MeshView::activeMesh() const
{
    if (m_showResult && m_hasResult)
        return m_result;
    return m_source;
}

bool MeshView::hasActiveMesh() const
{
    return (m_showResult && m_hasResult) || m_hasSource;
}

void MeshView::recomputeFrame()
{
    bool any = false;
    double minX = 0, minY = 0, minZ = 0, maxX = 0, maxY = 0, maxZ = 0;

    auto include = [&](const retopo::Mesh& mesh) {
        for (const auto& v : mesh.vertices) {
            if (!any) {
                minX = maxX = v.x;
                minY = maxY = v.y;
                minZ = maxZ = v.z;
                any = true;
            } else {
                minX = std::min(minX, v.x);
                minY = std::min(minY, v.y);
                minZ = std::min(minZ, v.z);
                maxX = std::max(maxX, v.x);
                maxY = std::max(maxY, v.y);
                maxZ = std::max(maxZ, v.z);
            }
        }
    };

    if (m_hasSource)
        include(m_source);
    if (m_hasResult)
        include(m_result);

    if (!any) {
        m_center = { 0, 0, 0 };
        m_radius = 1.0;
        return;
    }

    m_center = { (minX + maxX) * 0.5, (minY + maxY) * 0.5, (minZ + maxZ) * 0.5 };
    const double dx = maxX - minX;
    const double dy = maxY - minY;
    const double dz = maxZ - minZ;
    const double extent = std::max({ dx, dy, dz });
    m_radius = extent > 0 ? extent * 0.5 : 1.0;
}

QPointF MeshView::project(const retopo::Vec3& v, const QSize& size) const
{
    const double x = v.x - m_center.x;
    const double y = v.y - m_center.y;
    const double z = v.z - m_center.z;

    const double cy = std::cos(m_yaw);
    const double sy = std::sin(m_yaw);
    const double cp = std::cos(m_pitch);
    const double sp = std::sin(m_pitch);

    // Yaw about Y, then pitch about X.
    const double x1 = x * cy + z * sy;
    const double z1 = -x * sy + z * cy;
    const double y1 = y;
    const double y2 = y1 * cp - z1 * sp;

    const double scale = std::min(size.width(), size.height()) * 0.42
        / m_radius * m_zoom;

    return QPointF(size.width() * 0.5 + x1 * scale,
        size.height() * 0.5 - y2 * scale);
}

void MeshView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(rect(), kBackground);

    if (!hasActiveMesh()) {
        painter.setPen(kPlaceholder);
        QFont f = painter.font();
        f.setPointSizeF(f.pointSizeF() + 3.0);
        painter.setFont(f);
        painter.drawText(rect(), Qt::AlignCenter,
            QStringLiteral("Open an OBJ mesh to begin"));
        return;
    }

    const retopo::Mesh& mesh = activeMesh();
    const bool showingResult = m_showResult && m_hasResult;
    const QColor edgeColor = showingResult ? kResultEdge : kSourceEdge;

    // Precompute projected vertices once.
    QVector<QPointF> projected;
    projected.resize(static_cast<int>(mesh.vertices.size()));
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i)
        projected[static_cast<int>(i)] = project(mesh.vertices[i], size());

    QVector<QLineF> lines;
    lines.reserve(static_cast<int>(mesh.faces.size()) * 4);
    for (const auto& face : mesh.faces) {
        const std::size_t n = face.size();
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t a = face[i];
            const std::size_t b = face[(i + 1) % n];
            if (a >= mesh.vertices.size() || b >= mesh.vertices.size())
                continue;
            lines.append(QLineF(projected[static_cast<int>(a)],
                projected[static_cast<int>(b)]));
        }
    }

    painter.setPen(QPen(edgeColor, 1.0));
    painter.drawLines(lines);

    // Draw vertex dots only when the mesh is small enough to stay legible.
    if (mesh.vertices.size() <= 4000) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(kVertexDot);
        for (const auto& p : projected)
            painter.drawEllipse(p, 1.4, 1.4);
    }

    // Corner overlay: which mesh is displayed.
    painter.setPen(kPlaceholder);
    QFont f = painter.font();
    f.setPointSizeF(9.0);
    painter.setFont(f);
    const QString label = showingResult
        ? QStringLiteral("Retopologized  ·  %1 quads").arg(mesh.quadCount())
        : QStringLiteral("Original  ·  %1 tris").arg(mesh.triangleCount());
    painter.drawText(QRect(12, 10, width() - 24, 24), Qt::AlignLeft | Qt::AlignVCenter, label);
}

void MeshView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_dragging = true;
        m_lastPos = event->pos();
        setCursor(Qt::ClosedHandCursor);
    }
}

void MeshView::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_dragging)
        return;
    const QPoint delta = event->pos() - m_lastPos;
    m_lastPos = event->pos();
    m_yaw += delta.x() * 0.01;
    m_pitch += delta.y() * 0.01;
    m_pitch = std::clamp(m_pitch, -1.5, 1.5);
    update();
}

void MeshView::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_dragging = false;
        setCursor(Qt::OpenHandCursor);
    }
}

void MeshView::wheelEvent(QWheelEvent* event)
{
    const double steps = event->angleDelta().y() / 120.0;
    m_zoom *= std::pow(1.12, steps);
    m_zoom = std::clamp(m_zoom, 0.1, 40.0);
    update();
    event->accept();
}

void MeshView::mouseDoubleClickEvent(QMouseEvent*)
{
    resetView();
}
