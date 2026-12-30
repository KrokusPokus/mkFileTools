#ifndef LINKOVERLAY_H
#define LINKOVERLAY_H

#include <QFileInfo>
#include <QIcon>
#include <QPixmap>

// Marks symlinks with a small arrow in the bottom left corner (images in shared/res, drawn in their original size)
namespace LinkOverlay {

// Icon with the small arrow, for the list and details view
QIcon addToIcon(const QIcon &icon);

// Thumbnail with the larger arrow, in the corner of the visible part (icons are smaller than the thumbnail)
QPixmap addToThumbnail(const QPixmap &thumbnail);

// The file whose icon is to be shown: the target of a link, the file itself otherwise and for broken links
QFileInfo iconSource(const QFileInfo &fileInfo);

} // namespace LinkOverlay

#endif // LINKOVERLAY_H
