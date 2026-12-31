#include "devicespanel.h"

#include <QAbstractItemDelegate>
#include <QAction>
#include <QFileInfo>
#include <QFocusEvent>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QSortFilterProxyModel>
#include <QStyle>
#include <QToolTip>
#include <QUrl>

#include <KFilePlacesModel>
#include <KIO/FileSystemFreeSpaceJob>
#include <KIO/Global>
#include <Solid/Device>
#include <Solid/OpticalDisc>
#include <Solid/StorageAccess>

namespace {

constexpr int kIconSize = 22;
constexpr int kActionIconSize = 16;
constexpr int kMargin = 4;
constexpr int kBarHeight = 3;
constexpr int kSectionSpacing = 8;
constexpr int kFreeSpaceInterval = 60 * 1000;

// Heading of the section an item belongs to
constexpr int kSectionRole = Qt::UserRole;

QString mountPoint(const QModelIndex &index) {
    return index.data(KFilePlacesModel::UrlRole).toUrl().toLocalFile();
}

bool isSameOrInside(const QString &path, const QString &folder) {
    if (folder.isEmpty()) return false;
    return path == folder || path.startsWith(folder.endsWith(QLatin1Char('/')) ? folder : folder + QLatin1Char('/'));
}

bool isBusy(const QModelIndex &index) {
    const auto state = index.data(KFilePlacesModel::DeviceAccessibilityRole).value<KFilePlacesModel::DeviceAccessibility>();
    return state == KFilePlacesModel::SetupInProgress || state == KFilePlacesModel::TeardownInProgress;
}

bool hasEjectButton(const QModelIndex &index) {
    return !isBusy(index) && index.data(KFilePlacesModel::TeardownOverlayRecommendedRole).toBool();
}

// Area of the eject button, on the right of the item
QRect actionRect(const QRect &itemRect) {
    return QRect(itemRect.right() - kMargin - kActionIconSize + 1, itemRect.top() + (itemRect.height() - kActionIconSize) / 2,
                 kActionIconSize, kActionIconSize);
}

class DevicesFilterModel : public QSortFilterProxyModel
{
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

    QVariant data(const QModelIndex &index, int role) const override {
        // Only one section for now, removable devices are not separated from the others
        if (role == kSectionRole) return DevicesPanel::tr("Devices");
        return QSortFilterProxyModel::data(index, role);
    }

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override {
        const auto *places = static_cast<const KFilePlacesModel *>(sourceModel());
        const QModelIndex index = places->index(sourceRow, 0, sourceParent);
        const KFilePlacesModel::GroupType group = places->groupType(index);

        return places->isDevice(index)
            && (group == KFilePlacesModel::DevicesType || group == KFilePlacesModel::RemovableDevicesType)
            && !places->isHidden(index)     // hidden by the user in Dolphin
            && places->deviceForIndex(index).is<Solid::StorageAccess>();
    }
};

class DeviceDelegate : public QAbstractItemDelegate
{
public:
    explicit DeviceDelegate(DevicesPanel *panel) : QAbstractItemDelegate(panel), m_panel(panel) {}

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        return QSize(0, qMax(kIconSize, option.fontMetrics.height() + kBarHeight) + 2 * kMargin + m_panel->headerHeight(index));
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &itemOption, const QModelIndex &index) const override {
        painter->save();

        // From here on, option is only about the device below the heading
        QStyleOptionViewItem option = itemOption;
        const int headerHeight = m_panel->headerHeight(index);
        if (headerHeight > 0) {
            option.rect.setTop(option.rect.top() + headerHeight);
            drawHeader(painter, itemOption, option.rect.top(), index);
        }
        if (m_panel->isHeaderHovered()) {
            option.state &= ~QStyle::State_MouseOver;
        }

        option.widget->style()->drawPrimitive(QStyle::PE_PanelItemViewItem, &option, painter, option.widget);

        const bool selected = option.state & QStyle::State_Selected;
        const QPalette::ColorGroup group = (option.state & QStyle::State_Active) ? QPalette::Active : QPalette::Inactive;
        const QIcon::Mode iconMode = (selected && group == QPalette::Active) ? QIcon::Selected : QIcon::Normal;
        const QRect rect = option.rect;

        const QRect iconRect(rect.left() + kMargin, rect.top() + (rect.height() - kIconSize) / 2, kIconSize, kIconSize);
        index.data(Qt::DecorationRole).value<QIcon>().paint(painter, iconRect, Qt::AlignCenter, iconMode);

        QRect textRect(iconRect.right() + 1 + kMargin, rect.top(), 0, rect.height());
        textRect.setRight(rect.right() - kMargin);

        const bool busy = isBusy(index);
        if (busy || hasEjectButton(index)) {
            const QIcon icon = QIcon::fromTheme(busy ? QStringLiteral("view-refresh") : QStringLiteral("media-eject"));
            icon.paint(painter, actionRect(rect), Qt::AlignCenter, iconMode);
            textRect.setRight(actionRect(rect).left() - kMargin);
        }

        const DevicesPanel::FreeSpace space = m_panel->freeSpace(index);
        if (space.size > 0) {
            // Center text and bar together
            const int textHeight = option.fontMetrics.height();
            textRect.setTop(rect.top() + (rect.height() - textHeight - kBarHeight) / 2);
            textRect.setHeight(textHeight);

            const qreal ratio = qBound(0.0, qreal(space.used) / qreal(space.size), 1.0);
            const QRectF barRect(textRect.left(), textRect.bottom() + 1, textRect.width(), kBarHeight);
            QRectF usedRect = barRect;
            usedRect.setWidth(barRect.width() * ratio);

            QColor backColor = option.palette.color(group, selected ? QPalette::HighlightedText : QPalette::WindowText);
            backColor.setAlphaF(0.2f);
            QColor usedColor = option.palette.color(group, selected ? QPalette::HighlightedText : QPalette::Highlight);
            if (ratio > 0.95) {
                usedColor = QColor(0xda, 0x44, 0x53);   // almost full
            }

            painter->fillRect(barRect, backColor);
            painter->fillRect(usedRect, usedColor);
        }

        painter->setFont(option.font);
        painter->setPen(option.palette.color(group, selected ? QPalette::HighlightedText : QPalette::WindowText));
        painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                          option.fontMetrics.elidedText(index.data().toString(), Qt::ElideRight, textRect.width()));

        // Keyboard position, slightly inside so that it is visible on the highlighted device too
        if (option.state & QStyle::State_HasFocus) {
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(rect.adjusted(2, 2, -3, -3));
        }

        painter->restore();
    }

    bool helpEvent(QHelpEvent *event, QAbstractItemView *view, const QStyleOptionViewItem &, const QModelIndex &index) override {
        if (event->type() != QEvent::ToolTip || !index.isValid()) return false;

        if (!m_panel->deviceRect(index).contains(event->pos())) {
            QToolTip::hideText();
            return true;
        }

        // The name first, it may be elided
        QStringList lines { index.data().toString() };
        const QString details = index.data(Qt::ToolTipRole).toString();
        if (!details.isEmpty()) {
            lines << details;
        }
        const DevicesPanel::FreeSpace space = m_panel->freeSpace(index);
        if (space.size > 0) {
            lines << DevicesPanel::tr("%1 free of %2 (%3% used)")
                         .arg(KIO::convertSize(space.size - space.used), KIO::convertSize(space.size))
                         .arg(qRound(100.0 * qreal(space.used) / qreal(space.size)));
        }
        QToolTip::showText(event->globalPos(), lines.join(QLatin1Char('\n')), view, m_panel->deviceRect(index));
        return true;
    }

private:
    static void drawHeader(QPainter *painter, const QStyleOptionViewItem &option, int bottom, const QModelIndex &index) {
        const int textHeight = option.fontMetrics.height();
        const QRect rect(option.rect.left() + kMargin, bottom - kMargin / 2 - textHeight, option.rect.width() - 2 * kMargin, textHeight);

        painter->setFont(option.font);
        painter->setPen(option.palette.color(QPalette::PlaceholderText));
        painter->drawText(rect, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                          option.fontMetrics.elidedText(index.data(kSectionRole).toString(), Qt::ElideRight, rect.width()));
    }

    DevicesPanel *m_panel;
};

} // namespace

DevicesPanel::DevicesPanel(const SettingsManager &settings, QWidget *parent)
    : QListView(parent), m_settings(settings)
{
    m_placesModel = new KFilePlacesModel(this);
    m_devicesModel = new DevicesFilterModel(this);
    m_devicesModel->setSourceModel(m_placesModel);
    setModel(m_devicesModel);
    setItemDelegate(new DeviceDelegate(this));

    // Only the Tab key moves the keyboard focus here, mouse clicks leave it in the file view.
    // The selection shows the device of the current folder, the current index is the keyboard position.
    setFocusPolicy(Qt::TabFocus);
    setSelectionMode(QAbstractItemView::NoSelection);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setContextMenuPolicy(Qt::PreventContextMenu);   // see mousePressEvent()
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setResizeMode(QListView::Adjust);
    setFrameShape(QFrame::NoFrame);
    viewport()->setBackgroundRole(QPalette::Window);
    viewport()->setAttribute(Qt::WA_Hover);
    setMouseTracking(true);     // see mouseMoveEvent()

    m_freeSpaceTimer = new QTimer(this);
    m_freeSpaceTimer->setInterval(kFreeSpaceInterval);
    connect(m_freeSpaceTimer, &QTimer::timeout, this, [this]() {
        if (isActiveWindow()) {
            updateFreeSpace();
        }
    });

    const auto onDevicesChanged = [this]() {
        updateHighlight();
        updateFreeSpace();
    };
    connect(m_devicesModel, &QAbstractItemModel::rowsInserted, this, onDevicesChanged);
    connect(m_devicesModel, &QAbstractItemModel::dataChanged, this, onDevicesChanged);

    // Devices may have been shown or hidden in Dolphin
    connect(m_placesModel, &KFilePlacesModel::reloaded, m_devicesModel, &QSortFilterProxyModel::invalidate);
    connect(m_placesModel, &KFilePlacesModel::groupHiddenChanged, m_devicesModel, &QSortFilterProxyModel::invalidate);

    connect(m_placesModel, &KFilePlacesModel::setupDone, this, &DevicesPanel::onSetupDone);
    connect(m_placesModel, &KFilePlacesModel::errorMessage, this, [this](const QString &message) {
        QMessageBox::warning(window(), tr("Devices"), message);
    });
}

void DevicesPanel::setCurrentPath(const QString &path) {
    m_currentPath = QFileInfo(path).canonicalFilePath();    // the folder may be reached through a symlink
    updateHighlight();
}

DevicesPanel::FreeSpace DevicesPanel::freeSpace(const QModelIndex &index) const {
    if (!index.data(KFilePlacesModel::CapacityBarRecommendedRole).toBool()) return {};
    return m_freeSpace.value(mountPoint(index));
}

int DevicesPanel::headerHeight(const QModelIndex &index) const {
    const int row = index.row();
    if (row > 0 && index.siblingAtRow(row - 1).data(kSectionRole) == index.data(kSectionRole)) return 0;
    return fontMetrics().height() + kMargin + (row > 0 ? kSectionSpacing : 0);
}

QRect DevicesPanel::deviceRect(const QModelIndex &index) const {
    return visualRect(index).adjusted(0, headerHeight(index), 0, 0);
}

// Like indexAt(), but invalid on a heading
QModelIndex DevicesPanel::deviceAt(const QPoint &pos) const {
    const QModelIndex index = indexAt(pos);
    return index.isValid() && deviceRect(index).contains(pos) ? index : QModelIndex();
}

void DevicesPanel::updateHighlight() {
    // The device with the longest matching mount point
    QModelIndex best;
    qsizetype bestLength = 0;
    for (int row = 0; row < m_devicesModel->rowCount(); ++row) {
        const QModelIndex index = m_devicesModel->index(row, 0);
        const QString root = mountPoint(index);
        if (root.length() > bestLength && isSameOrInside(m_currentPath, root)) {
            best = index;
            bestLength = root.length();
        }
    }

    if (best.isValid()) {
        selectionModel()->select(best, QItemSelectionModel::ClearAndSelect);
    } else {
        selectionModel()->clearSelection();
    }
}

void DevicesPanel::updateFreeSpace() {
    if (!isVisible()) return;

    for (int row = 0; row < m_devicesModel->rowCount(); ++row) {
        const QModelIndex index = m_devicesModel->index(row, 0);
        if (!index.data(KFilePlacesModel::CapacityBarRecommendedRole).toBool()) continue;

        const QString path = mountPoint(index);
        if (path.isEmpty()) continue;

        KIO::FileSystemFreeSpaceJob *job = KIO::fileSystemFreeSpace(QUrl::fromLocalFile(path));
        connect(job, &KJob::result, this, [this, job, path]() {
            if (job->error()) return;
            m_freeSpace.insert(path, { job->size(), job->size() - job->availableSize() });
            viewport()->update();
        });
    }
}

void DevicesPanel::open(const QModelIndex &index, OpenMode mode) {
    if (!index.isValid()) return;

    if (index.data(KFilePlacesModel::SetupNeededRole).toBool()) {
        m_pendingIndex = m_devicesModel->mapToSource(index);
        m_pendingMode = mode;
        m_placesModel->requestSetup(m_pendingIndex);
        return;
    }

    const QString path = mountPoint(index);
    if (path.isEmpty()) return;

    // A device that is still being mounted must not open on top of this one
    m_pendingIndex = QPersistentModelIndex();

    if (mode == OpenMode::Here) {
        emit openRequested(path);
    } else if (mode == OpenMode::NewWindow) {
        emit openInNewWindowRequested(path);
    }
}

void DevicesPanel::onSetupDone(const QModelIndex &sourceIndex, bool success) {
    if (!m_pendingIndex.isValid() || m_pendingIndex != sourceIndex) return;

    m_pendingIndex = QPersistentModelIndex();
    if (success) {
        open(m_devicesModel->mapFromSource(sourceIndex), m_pendingMode);
    }
}

void DevicesPanel::ejectOrUnmount(const QModelIndex &index, bool eject) {
    if (!index.isValid()) return;

    const QPersistentModelIndex sourceIndex = m_devicesModel->mapToSource(index);
    const QString path = mountPoint(index);
    if (isSameOrInside(m_currentPath, path)) {
        emit leaveDeviceRequested();
    }
    if (!sourceIndex.isValid()) return;

    if (eject) {
        m_placesModel->requestEject(sourceIndex);
    } else {
        m_placesModel->requestTeardown(sourceIndex);
    }
}

void DevicesPanel::showContextMenu(const QModelIndex &index, const QPoint &globalPos) {
    if (!index.isValid()) return;

    const QPersistentModelIndex persistentIndex = index;    // the device may disappear while the menu is open
    const QModelIndex sourceIndex = m_devicesModel->mapToSource(index);

    QMenu menu(this);
    const QAction *openAction = menu.addAction(QIcon::fromTheme("document-open-folder"), tr("Open"));
    const QAction *newWindowAction = menu.addAction(QIcon::fromTheme("window-new"), tr("Open in new window"));
    menu.addSeparator();

    const QAction *mountAction = nullptr;
    if (index.data(KFilePlacesModel::SetupNeededRole).toBool()) {
        mountAction = menu.addAction(QIcon::fromTheme("media-mount"), tr("Mount"));
    }

    // Text and icon from KIO: "Unmount", "Safely Remove", ... Only if mounted, otherwise nullptr
    QAction *unmountAction = m_placesModel->teardownActionForIndex(sourceIndex);
    if (unmountAction) {
        unmountAction->setParent(&menu);
        if (!m_placesModel->isTeardownAllowed(sourceIndex)) {
            unmountAction->setEnabled(false);
        }
        menu.addAction(unmountAction);
    }

    // Only for optical discs, otherwise nullptr
    QAction *ejectAction = m_placesModel->ejectActionForIndex(sourceIndex);
    if (ejectAction) {
        ejectAction->setParent(&menu);
        menu.addAction(ejectAction);
    }

    if (!m_settings.showIconsInMenu) {
        const QList<QAction *> actions = menu.actions();
        for (QAction *action : actions) {
            action->setIconVisibleInMenu(false);
        }
    }

    const QAction *chosen = menu.exec(globalPos);
    if (!chosen || !persistentIndex.isValid()) return;

    if (chosen == openAction) {
        open(persistentIndex, OpenMode::Here);
    } else if (chosen == newWindowAction) {
        open(persistentIndex, OpenMode::NewWindow);
    } else if (chosen == mountAction) {
        open(persistentIndex, OpenMode::None);
    } else if (chosen == unmountAction) {
        ejectOrUnmount(persistentIndex, false);
    } else if (chosen == ejectAction) {
        ejectOrUnmount(persistentIndex, true);
    }
}

void DevicesPanel::focusInEvent(QFocusEvent *event) {
    // Start at the device of the current folder
    if (event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason) {
        const QModelIndexList selected = selectionModel()->selectedIndexes();
        if (!selected.isEmpty()) {
            selectionModel()->setCurrentIndex(selected.first(), QItemSelectionModel::NoUpdate);
        }
    }
    QListView::focusInEvent(event);     // takes the first device if there is no current one
}

void DevicesPanel::keyPressEvent(QKeyEvent *event) {
    const QModelIndex index = currentIndex();
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    const int lastRow = m_devicesModel->rowCount() - 1;

    const auto moveTo = [this, lastRow](int row) {
        if (lastRow < 0) return;
        const QModelIndex target = m_devicesModel->index(qBound(0, row, lastRow), 0);
        selectionModel()->setCurrentIndex(target, QItemSelectionModel::NoUpdate);
        scrollTo(target);
    };

    if (modifiers == Qt::NoModifier) {
        switch (event->key()) {
        case Qt::Key_Up:     moveTo(index.row() - 1); return;
        case Qt::Key_Down:   moveTo(index.row() + 1); return;
        case Qt::Key_Home:   moveTo(0); return;
        case Qt::Key_End:    moveTo(lastRow); return;
        case Qt::Key_Return:
        case Qt::Key_Enter:  open(index, OpenMode::Here); return;
        case Qt::Key_Escape: emit closeRequested(); return;
        case Qt::Key_Menu:   showContextMenu(index, viewport()->mapToGlobal(deviceRect(index).center())); return;
        default: break;
        }
    } else if (modifiers == Qt::ControlModifier && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        open(index, OpenMode::NewWindow);
        return;
    }

    event->ignore();
}

// The base class is left out in the mouse events, it would change the selection.

void DevicesPanel::mousePressEvent(QMouseEvent *event) {
    const QPoint pos = event->position().toPoint();
    const QModelIndex index = deviceAt(pos);

    m_pressedIndex = index;
    m_pressedOnEject = index.isValid() && hasEjectButton(index) && actionRect(deviceRect(index)).contains(pos);

    if (event->button() == Qt::RightButton && !m_settings.menuOnMouseUp) {
        showContextMenu(index, event->globalPosition().toPoint());
    }
}

void DevicesPanel::mouseReleaseEvent(QMouseEvent *event) {
    const QPoint pos = event->position().toPoint();
    const QModelIndex index = deviceAt(pos);
    const bool samePlace = index.isValid() && m_pressedIndex == index;
    m_pressedIndex = QPersistentModelIndex();

    // Act only if the button is released over the same item it was pressed on
    if (!samePlace) return;

    if (event->button() == Qt::LeftButton) {
        if (m_pressedOnEject) {
            if (hasEjectButton(index) && actionRect(deviceRect(index)).contains(pos)) {
                const bool isDisc = m_placesModel->deviceForIndex(m_devicesModel->mapToSource(index)).is<Solid::OpticalDisc>();
                ejectOrUnmount(index, isDisc);
            }
        } else {
            open(index, OpenMode::Here);
        }
    } else if (event->button() == Qt::MiddleButton) {
        open(index, OpenMode::NewWindow);
    } else if (event->button() == Qt::RightButton && m_settings.menuOnMouseUp) {
        showContextMenu(index, event->globalPosition().toPoint());
    }
}

void DevicesPanel::mouseMoveEvent(QMouseEvent *event) {
    // Do not show a device as hovered while the mouse is on the heading above it
    const QPoint pos = event->position().toPoint();
    const bool headerHovered = indexAt(pos).isValid() && !deviceAt(pos).isValid();
    if (m_headerHovered != headerHovered) {
        m_headerHovered = headerHovered;
        viewport()->update();
    }
    event->accept();
}

// The first click has already opened the device
void DevicesPanel::mouseDoubleClickEvent(QMouseEvent *event) {
    event->accept();
}

void DevicesPanel::showEvent(QShowEvent *event) {
    QListView::showEvent(event);
    updateFreeSpace();
    m_freeSpaceTimer->start();
}

void DevicesPanel::hideEvent(QHideEvent *event) {
    m_freeSpaceTimer->stop();
    QListView::hideEvent(event);
}

void DevicesPanel::changeEvent(QEvent *event) {
    QListView::changeEvent(event);
    if (event->type() == QEvent::ActivationChange && isActiveWindow()) {
        updateFreeSpace();
    }
}
