#include "flowview.h"
#include "flowscene.h"

#include "../core/plugintypes.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMouseEvent>
#include <QMimeData>
#include <QPainter>
#include <QScrollBar>
#include <QVarLengthArray>
#include <QWheelEvent>

#include <cmath>

using namespace OVP;

namespace {
constexpr qreal kZoomStep = 1.15;
/** 手动缩放的下限：再小就只剩一片点阵，什么都看不清 */
constexpr qreal kMinZoom = 0.10;
/** 手动缩放的上限 */
constexpr qreal kMaxZoom = 3.00;
/** 适应视图时四周留出的场景单位，避免节点贴边 */
constexpr qreal kFitMargin = 60.0;
}

FlowView::FlowView(QWidget *parent)
    : QGraphicsView(parent)
    , m_scene(new FlowScene(this))
{
    setScene(m_scene);
    applySettings();
}

FlowView::FlowView(FlowScene *scene, QWidget *parent)
    : QGraphicsView(parent)
    , m_scene(scene)
{
    setScene(m_scene);
    applySettings();
}

FlowView::~FlowView() = default;

void FlowView::applySettings()
{
    setRenderHint(QPainter::Antialiasing);
    // 只重绘脏区：大流程图下 FullViewportUpdate 会让任何局部改动都触发整屏重绘
    setViewportUpdateMode(SmartViewportUpdate);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setDragMode(RubberBandDrag);
    // 缩放以鼠标位置为锚点；窗口尺寸变化时保持中心不动，
    // 用 AnchorUnderMouse 在拖动/最大化时会连带改变缩放，导致画布莫名其妙变小
    setTransformationAnchor(AnchorUnderMouse);
    setResizeAnchor(AnchorViewCenter);
    setAcceptDrops(true);
    setFrameShape(QFrame::NoFrame);
    setBackgroundBrush(QColor(14, 19, 24));
}

void FlowView::drawBackground(QPainter *painter, const QRectF &rect)
{
    painter->fillRect(rect, QColor(14, 19, 24));

    // Keep the drafting dots readable at every zoom level without drawing a
    // dense mesh when a large flow is fitted into the viewport.
    const qreal zoom = qMax(qAbs(painter->worldTransform().m11()), 0.001);
    qreal spacing = 24.0;
    while (spacing * zoom < 14.0)
        spacing *= 2.0;

    const qreal left = std::floor(rect.left() / spacing) * spacing;
    const qreal top = std::floor(rect.top() / spacing) * spacing;
    QVarLengthArray<QPointF, 1024> points;
    for (qreal x = left; x <= rect.right(); x += spacing) {
        for (qreal y = top; y <= rect.bottom(); y += spacing)
            points.append(QPointF(x, y));
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    QPen dotPen(QColor(48, 62, 73));
    dotPen.setCosmetic(true);
    dotPen.setWidthF(1.0);
    painter->setPen(dotPen);
    painter->drawPoints(points.constData(), points.size());
    painter->restore();
}

qreal FlowView::currentScale() const
{
    // 本视图不做旋转/斜切，m11 就是当前缩放系数
    return transform().m11();
}

void FlowView::applyZoom(qreal factor)
{
    const qreal current = currentScale();
    if (current <= 0.0)
        return;

    qreal target = current * factor;
    // 只朝一个方向夹紧：当前值本身已经越过限制（例如「适应」把大流程缩到 0.05）时，
    // 另一个方向仍然要能动，否则会卡死在过小的比例上回不来。
    if (factor > 1.0)
        target = qMin(target, qMax(kMaxZoom, current));
    else
        target = qMax(target, qMin(kMinZoom, current));

    if (qFuzzyCompare(target, current))
        return;

    const qreal ratio = target / current;
    scale(ratio, ratio);
}

void FlowView::zoomIn()
{
    applyZoom(kZoomStep);
}

void FlowView::zoomOut()
{
    applyZoom(1.0 / kZoomStep);
}

void FlowView::zoomFit()
{
    if (!m_scene)
        return;

    // 用实际内容包围盒，而不是 sceneRect（场景是 10000×10000 的绘制区，
    // 按它 fit 会直接把画布缩到 5% 左右，什么都看不见）
    QRectF content = m_scene->itemsBoundingRect();
    if (content.isEmpty()) {
        resetTransform();
        centerOn(QPointF(0.0, 0.0));
        return;
    }

    content = content.adjusted(-kFitMargin, -kFitMargin, kFitMargin, kFitMargin);
    fitInView(content, Qt::KeepAspectRatio);

    // fitInView 不受缩放上限约束：节点很少时会被放得过大，夹到上限并重新居中
    const qreal fitted = currentScale();
    if (fitted > kMaxZoom) {
        const qreal ratio = kMaxZoom / fitted;
        scale(ratio, ratio);
        centerOn(content.center());
    }
}

void FlowView::wheelEvent(QWheelEvent *event)
{
    if (event->angleDelta().y() > 0)
        zoomIn();
    else
        zoomOut();
    event->accept();
}

void FlowView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::MiddleButton) {
        // 中键平移：不进入场景，避免与节点/连线的选择、框选冲突
        m_panning = true;
        m_panAnchor = event->position().toPoint();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QGraphicsView::mousePressEvent(event);
}

void FlowView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_panning) {
        const QPoint pos = event->position().toPoint();
        const QPoint delta = pos - m_panAnchor;
        m_panAnchor = pos;

        // 滚动条单位即视口像素，直接减去位移量即可
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());
        verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());
        event->accept();
        return;
    }
    QGraphicsView::mouseMoveEvent(event);
}

void FlowView::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_panning && event->button() == Qt::MiddleButton) {
        m_panning = false;
        unsetCursor();
        event->accept();
        return;
    }
    QGraphicsView::mouseReleaseEvent(event);
}

void FlowView::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasFormat(pluginIdMimeType()))
        event->acceptProposedAction();
    else
        event->ignore();
}

void FlowView::dragMoveEvent(QDragMoveEvent *event)
{
    if (event->mimeData()->hasFormat(pluginIdMimeType()))
        event->acceptProposedAction();
    else
        event->ignore();
}

void FlowView::dropEvent(QDropEvent *event)
{
    if (event->mimeData()->hasFormat(pluginIdMimeType())) {
        const QString pluginId = QString::fromUtf8(event->mimeData()->data(pluginIdMimeType()));
        if (m_scene)
            m_scene->addPluginNode(pluginId, mapToScene(event->position().toPoint()));
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}
