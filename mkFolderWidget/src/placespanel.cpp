#include "placespanel.h"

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

QString localPath(const QModelIndex &index) {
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

class PlacesFilterModel : public QSortFilterProxyModel
{
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

    QVariant data(const QModelIndex &index, int role) const override {
        if (role == kSectionRole) {
            // Removable devices are not separated from the others
            const auto *places = static_cast<const KFilePlacesModel *>(sourceModel());
            return places->isDevice(mapToSource(index)) ? PlacesPanel::tr("Devices") : PlacesPanel::tr("Places");
        }
        return QSortFilterProxyModel::data(index, role);
    }

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override {
        const auto *places = static_cast<const KFilePlacesModel *>(sourceModel());
        const QModelIndex index = places->index(sourceRow, 0, sourceParent);
        const KFilePlacesModel::GroupType group = places->groupType(index);

        if (places->isHidden(index)) return false;      // hidden by the user in Dolphin

        if (places->isDevice(index)) {
            return (group == KFilePlacesModel::DevicesType || group == KFilePlacesModel::RemovableDevicesType)
                && places->deviceForIndex(index).is<Solid::StorageAccess>();
        }
        return group == KFilePlacesModel::PlacesType && places->url(index).isLocalFile();
    }
};

class PlaceDelegate : public QAbstractItemDelegate
{
public:
    explicit PlaceDelegate(PlacesPanel *panel) : QAbstractItemDelegate(panel), m_panel(panel) {}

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

        const PlacesPanel::FreeSpace space = m_panel->freeSpace(index);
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
            // State_Active also requires the keyboard focus, but here only the window counts (like in Dolphin)
            const QPalette::ColorGroup windowGroup = m_panel->isActiveWindow() ? QPalette::Active : QPalette::Inactive;
            QColor usedColor = selected ? option.palette.color(group, QPalette::HighlightedText)
                                        : option.palette.color(windowGroup, QPalette::Highlight);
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

        if (!m_panel->itemRect(index).contains(event->pos())) {
            QToolTip::hideText();
            return true;
        }

        // The name first, it may be elided
        QStringList lines { index.data().toString() };
        const QString details = index.data(Qt::ToolTipRole).toString();
        if (!details.isEmpty()) {
            lines << details;
        }
        const PlacesPanel::FreeSpace space = m_panel->freeSpace(index);
        if (space.size > 0) {
            lines << PlacesPanel::tr("%1 free of %2 (%3% used)")
                         .arg(KIO::convertSize(space.size - space.used), KIO::convertSize(space.size))
                         .arg(qRound(100.0 * qreal(space.used) / qreal(space.size)));
        }
        QToolTip::showText(event->globalPos(), lines.join(QLatin1Char('\n')), view, m_panel->itemRect(index));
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

    PlacesPanel *m_panel;
};

} // namespace

PlacesPanel::PlacesPanel(const SettingsManager &settings, QWidget *parent)
    : QListView(parent), m_settings(settings)
{
    m_placesModel = new KFilePlacesModel(this);
    m_filterModel = new PlacesFilterModel(this);
    m_filterModel->setSourceModel(m_placesModel);
    setModel(m_filterModel);
    setItemDelegate(new PlaceDelegate(this));

    // Only the Tab key moves the keyboard focus here, mouse clicks leave it in the file view.
    // The selection shows the place of the current folder, the current index is the keyboard position.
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

    const auto onPlacesChanged = [this]() {
        updateHighlight();
        updateFreeSpace();
    };
    connect(m_filterModel, &QAbstractItemModel::rowsInserted, this, onPlacesChanged);
    connect(m_filterModel, &QAbstractItemModel::rowsRemoved, this, onPlacesChanged);
    connect(m_filterModel, &QAbstractItemModel::dataChanged, this, onPlacesChanged);

    // Places may have been changed, shown or hidden in Dolphin
    connect(m_placesModel, &KFilePlacesModel::reloaded, m_filterModel, &QSortFilterProxyModel::invalidate);
    connect(m_placesModel, &KFilePlacesModel::groupHiddenChanged, m_filterModel, &QSortFilterProxyModel::invalidate);

    connect(m_placesModel, &KFilePlacesModel::setupDone, this, &PlacesPanel::onSetupDone);
    connect(m_placesModel, &KFilePlacesModel::errorMessage, this, [this](const QString &message) {
        QMessageBox::warning(window(), tr("Devices"), message);
    });
}

void PlacesPanel::setCurrentPath(const QString &path) {
    m_currentPath = path;
    m_currentCanonicalPath = QFileInfo(path).canonicalFilePath();   // the folder may be reached through a symlink
    updateHighlight();
}

PlacesPanel::FreeSpace PlacesPanel::freeSpace(const QModelIndex &index) const {
    if (!index.data(KFilePlacesModel::CapacityBarRecommendedRole).toBool()) return {};
    return m_freeSpace.value(localPath(index));
}

int PlacesPanel::headerHeight(const QModelIndex &index) const {
    const int row = index.row();
    if (row > 0 && index.siblingAtRow(row - 1).data(kSectionRole) == index.data(kSectionRole)) return 0;
    return kSectionSpacing + fontMetrics().height() + kMargin;
}

QRect PlacesPanel::itemRect(const QModelIndex &index) const {
    return visualRect(index).adjusted(0, headerHeight(index), 0, 0);
}

// Like indexAt(), but invalid on a heading
QModelIndex PlacesPanel::itemAt(const QPoint &pos) const {
    const QModelIndex index = indexAt(pos);
    return index.isValid() && itemRect(index).contains(pos) ? index : QModelIndex();
}

void PlacesPanel::updateHighlight() {
    // The place or device with the longest matching path
    QModelIndex best;
    qsizetype bestLength = 0;
    for (int row = 0; row < m_filterModel->rowCount(); ++row) {
        const QModelIndex index = m_filterModel->index(row, 0);
        const QString root = localPath(index);
        if (root.length() > bestLength && (isSameOrInside(m_currentPath, root) || isSameOrInside(m_currentCanonicalPath, root))) {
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

void PlacesPanel::updateFreeSpace() {
    if (!isVisible()) return;

    for (int row = 0; row < m_filterModel->rowCount(); ++row) {
        const QModelIndex index = m_filterModel->index(row, 0);
        if (!index.data(KFilePlacesModel::CapacityBarRecommendedRole).toBool()) continue;

        const QString path = localPath(index);
        if (path.isEmpty()) continue;

        KIO::FileSystemFreeSpaceJob *job = KIO::fileSystemFreeSpace(QUrl::fromLocalFile(path));
        connect(job, &KJob::result, this, [this, job, path]() {
            if (job->error()) return;
            m_freeSpace.insert(path, { job->size(), job->size() - job->availableSize() });
            viewport()->update();
        });
    }
}

void PlacesPanel::open(const QModelIndex &index, OpenMode mode) {
    if (!index.isValid()) return;

    if (index.data(KFilePlacesModel::SetupNeededRole).toBool()) {
        m_pendingIndex = m_filterModel->mapToSource(index);
        m_pendingMode = mode;
        m_placesModel->requestSetup(m_pendingIndex);
        return;
    }

    const QString path = localPath(index);
    if (path.isEmpty()) return;

    // A device that is still being mounted must not open on top of this one
    m_pendingIndex = QPersistentModelIndex();

    if (mode == OpenMode::Here) {
        emit openRequested(path);
    } else if (mode == OpenMode::NewWindow) {
        emit openInNewWindowRequested(path);
    }
}

void PlacesPanel::onSetupDone(const QModelIndex &sourceIndex, bool success) {
    if (!m_pendingIndex.isValid() || m_pendingIndex != sourceIndex) return;

    m_pendingIndex = QPersistentModelIndex();
    if (success) {
        open(m_filterModel->mapFromSource(sourceIndex), m_pendingMode);
    }
}

void PlacesPanel::ejectOrUnmount(const QModelIndex &index, bool eject) {
    if (!index.isValid()) return;

    const QPersistentModelIndex sourceIndex = m_filterModel->mapToSource(index);
    const QString path = localPath(index);
    if (isSameOrInside(m_currentCanonicalPath, path)) {
        emit leaveDeviceRequested();
    }
    if (!sourceIndex.isValid()) return;

    if (eject) {
        m_placesModel->requestEject(sourceIndex);
    } else {
        m_placesModel->requestTeardown(sourceIndex);
    }
}

void PlacesPanel::showContextMenu(const QModelIndex &index, const QPoint &globalPos) {
    if (!index.isValid()) return;

    const QPersistentModelIndex persistentIndex = index;    // the device may disappear while the menu is open
    const QModelIndex sourceIndex = m_filterModel->mapToSource(index);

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

void PlacesPanel::focusInEvent(QFocusEvent *event) {
    // Start at the place of the current folder
    if (event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason) {
        const QModelIndexList selected = selectionModel()->selectedIndexes();
        if (!selected.isEmpty()) {
            selectionModel()->setCurrentIndex(selected.first(), QItemSelectionModel::NoUpdate);
        }
    }
    QListView::focusInEvent(event);     // takes the first device if there is no current one
}

void PlacesPanel::keyPressEvent(QKeyEvent *event) {
    const QModelIndex index = currentIndex();
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    const int lastRow = m_filterModel->rowCount() - 1;

    const auto moveTo = [this, lastRow](int row) {
        if (lastRow < 0) return;
        const QModelIndex target = m_filterModel->index(qBound(0, row, lastRow), 0);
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
        case Qt::Key_Menu:   showContextMenu(index, viewport()->mapToGlobal(itemRect(index).center())); return;
        default: break;
        }
    } else if (modifiers == Qt::ControlModifier && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        open(index, OpenMode::NewWindow);
        return;
    }

    event->ignore();
}

// The base class is left out in the mouse events, it would change the selection.

void PlacesPanel::mousePressEvent(QMouseEvent *event) {
    const QPoint pos = event->position().toPoint();
    const QModelIndex index = itemAt(pos);

    m_pressedIndex = index;
    m_pressedOnEject = index.isValid() && hasEjectButton(index) && actionRect(itemRect(index)).contains(pos);

    if (event->button() == Qt::RightButton && !m_settings.menuOnMouseUp) {
        showContextMenu(index, event->globalPosition().toPoint());
    }
}

void PlacesPanel::mouseReleaseEvent(QMouseEvent *event) {
    const QPoint pos = event->position().toPoint();
    const QModelIndex index = itemAt(pos);
    const bool samePlace = index.isValid() && m_pressedIndex == index;
    m_pressedIndex = QPersistentModelIndex();

    // Act only if the button is released over the same item it was pressed on
    if (!samePlace) return;

    if (event->button() == Qt::LeftButton) {
        if (m_pressedOnEject) {
            if (hasEjectButton(index) && actionRect(itemRect(index)).contains(pos)) {
                const bool isDisc = m_placesModel->deviceForIndex(m_filterModel->mapToSource(index)).is<Solid::OpticalDisc>();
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

void PlacesPanel::mouseMoveEvent(QMouseEvent *event) {
    // Do not show a device as hovered while the mouse is on the heading above it
    const QPoint pos = event->position().toPoint();
    const bool headerHovered = indexAt(pos).isValid() && !itemAt(pos).isValid();
    if (m_headerHovered != headerHovered) {
        m_headerHovered = headerHovered;
        viewport()->update();
    }
    event->accept();
}

// The first click has already opened the device
void PlacesPanel::mouseDoubleClickEvent(QMouseEvent *event) {
    event->accept();
}

void PlacesPanel::showEvent(QShowEvent *event) {
    QListView::showEvent(event);
    updateFreeSpace();
    m_freeSpaceTimer->start();
}

void PlacesPanel::hideEvent(QHideEvent *event) {
    m_freeSpaceTimer->stop();
    QListView::hideEvent(event);
}

void PlacesPanel::changeEvent(QEvent *event) {
    QListView::changeEvent(event);
    if (event->type() == QEvent::ActivationChange && isActiveWindow()) {
        updateFreeSpace();
    }
}
