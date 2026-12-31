#ifndef DEVICESPANEL_H
#define DEVICESPANEL_H

#include "settingsmanager.h"

#include <QHash>
#include <QListView>
#include <QPersistentModelIndex>
#include <QTimer>

class KFilePlacesModel;
class QSortFilterProxyModel;

// List of the storage devices, like the "Devices" and "Removable Devices" sections of Dolphin's places panel.
// Device list, mounting, unmounting and error messages come from KFilePlacesModel (KIO), only the view is our own.
// Devices without a local path (phones, audio CDs) are left out: mkFolderWidget cannot browse them.
class DevicesPanel : public QListView
{
    Q_OBJECT

public:
    explicit DevicesPanel(const SettingsManager &settings, QWidget *parent = nullptr);

    // Highlights the device that contains path
    void setCurrentPath(const QString &path);

    struct FreeSpace {
        quint64 size = 0;
        quint64 used = 0;
    };
    FreeSpace freeSpace(const QModelIndex &index) const;

    // The heading of a section is not an item of its own, it is drawn above the first item of the section.
    // headerHeight() is 0 for all other items, deviceRect() is the area of the item without the heading.
    int headerHeight(const QModelIndex &index) const;
    QRect deviceRect(const QModelIndex &index) const;
    bool isHeaderHovered() const { return m_headerHovered; }

signals:
    void openRequested(const QString &path);
    void openInNewWindowRequested(const QString &path);
    // Emitted right before unmounting the device that contains the current path
    void leaveDeviceRequested();
    void closeRequested();

protected:
    void changeEvent(QEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    enum class OpenMode { None, Here, NewWindow };

    QModelIndex deviceAt(const QPoint &pos) const;
    void ejectOrUnmount(const QModelIndex &index, bool eject);
    void onSetupDone(const QModelIndex &sourceIndex, bool success);
    void open(const QModelIndex &index, OpenMode mode);
    void showContextMenu(const QModelIndex &index, const QPoint &globalPos);
    void updateFreeSpace();
    void updateHighlight();

    const SettingsManager &m_settings;
    KFilePlacesModel *m_placesModel = nullptr;
    QSortFilterProxyModel *m_devicesModel = nullptr;
    QTimer *m_freeSpaceTimer = nullptr;
    QHash<QString, FreeSpace> m_freeSpace;  // by mount point
    QString m_currentPath;

    QPersistentModelIndex m_pressedIndex;
    bool m_pressedOnEject = false;
    bool m_headerHovered = false;

    // Device to open as soon as it is mounted (index of m_placesModel)
    QPersistentModelIndex m_pendingIndex;
    OpenMode m_pendingMode = OpenMode::None;
};

#endif // DEVICESPANEL_H
