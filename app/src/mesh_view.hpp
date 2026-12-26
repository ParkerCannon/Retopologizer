#pragma once

#include "retopologizer/mesh.hpp"

#include <QPoint>
#include <QWidget>

// Lightweight, dependency-free 3D wireframe viewer. Meshes are projected
// orthographically and drawn with QPainter; the user can orbit with the left
// mouse button and zoom with the wheel. This keeps the GUI free of OpenGL
// context/version pitfalls while still showing topology clearly.
class MeshView : public QWidget {
    Q_OBJECT

public:
    explicit MeshView(QWidget* parent = nullptr);

    void setSource(const retopo::Mesh& mesh);
    void setResult(const retopo::Mesh& mesh);
    void clearResult();
    void clearAll();

    void setShowResult(bool show);
    bool showResult() const { return m_showResult; }

    void resetView();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    const retopo::Mesh& activeMesh() const;
    bool hasActiveMesh() const;
    void recomputeFrame();
    QPointF project(const retopo::Vec3& v, const QSize& size) const;

    retopo::Mesh m_source;
    retopo::Mesh m_result;
    bool m_hasSource = false;
    bool m_hasResult = false;
    bool m_showResult = true;

    double m_yaw = 0.7;
    double m_pitch = 0.42;
    double m_zoom = 1.0;

    QPoint m_lastPos;
    bool m_dragging = false;

    // Cached framing derived from whichever meshes are loaded.
    retopo::Vec3 m_center;
    double m_radius = 1.0;
};
