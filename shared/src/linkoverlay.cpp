#include "linkoverlay.h"

#include <QIconEngine>
#include <QPainter>

// Has to be called outside of a namespace. Without it the resources of a static library are not found
static void initSharedResources() {
    Q_INIT_RESOURCE(shared);
}

namespace {

QImage loadArrow(const QString &path) {
    initSharedResources();
    return QImage(path);
}

void drawArrow(QPainter *painter, const QRect &rect, const QImage &arrow) {
    painter->drawImage(QPoint(rect.left(), rect.top() + rect.height() - arrow.height()), arrow);
}

// Area of all clearly visible pixels, the whole image if there are none
QRect visibleRect(const QImage &image) {
    constexpr int minAlpha = 64; // ignores the faint frame around icons
    QRect visible;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(image.pixel(x, y)) >= minAlpha) {
                visible |= QRect(x, y, 1, 1);
            }
        }
    }
    return visible.isEmpty() ? image.rect() : visible;
}

// Draws the arrow at the time of painting, so that it keeps its size for every icon size
class LinkIconEngine : public QIconEngine {
public:
    explicit LinkIconEngine(const QIcon &icon) : m_icon(icon) {}

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override {
        static const QImage arrow = loadArrow(QStringLiteral(":/shared/link-overlay-7.png"));
        m_icon.paint(painter, rect, Qt::AlignCenter, mode, state);
        drawArrow(painter, rect, arrow);
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, 1.0);
    }

    // 'size' is in device independent pixels
    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
        QPixmap result((QSizeF(size) * scale).toSize());
        result.setDevicePixelRatio(scale);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        paint(&painter, QRect(QPoint(0, 0), size), mode, state);
        return result;
    }

    QIconEngine *clone() const override { return new LinkIconEngine(*this); }

private:
    QIcon m_icon;
};

} // namespace

namespace LinkOverlay {

QIcon addToIcon(const QIcon &icon) {
    return QIcon(new LinkIconEngine(icon));
}

QPixmap addToThumbnail(const QPixmap &thumbnail) {
    static const QImage arrow = loadArrow(QStringLiteral(":/shared/link-overlay-9.png"));
    QPixmap result = thumbnail;
    const qreal scale = thumbnail.devicePixelRatio();
    const QRect pixels = visibleRect(thumbnail.toImage());
    const QRect rect = QRectF(pixels.x() / scale, pixels.y() / scale, pixels.width() / scale, pixels.height() / scale).toRect();
    QPainter painter(&result);
    drawArrow(&painter, rect, arrow);
    return result;
}

QFileInfo iconSource(const QFileInfo &fileInfo) {
    if (fileInfo.isSymbolicLink() && fileInfo.exists()) {
        return QFileInfo(fileInfo.canonicalFilePath());
    }
    return fileInfo;
}

} // namespace LinkOverlay
