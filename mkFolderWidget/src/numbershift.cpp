#include "numbershift.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSet>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <tuple>

namespace {
constexpr int kMaxDigits = 15;          // fits into qint64 with room for the shift
constexpr int kMaxFileNameBytes = 255;
constexpr int kMaxGapsShown = 3;

bool existsOnDisk(const QString &path) {
    const QFileInfo info(path);
    return info.exists() || info.isSymLink(); // also broken links
}

// Length of the name without its extension. Digits only (archive.7z.001) or text with spaces (Vol. 3 Extra) is none.
qsizetype baseNameLength(const QString &name, bool isDir) {
    static const QRegularExpression noExtension(QStringLiteral("^[0-9]*$|\\s"));
    const qsizetype lastDot = name.lastIndexOf('.');
    if (isDir || lastDot <= 0 || noExtension.match(name.sliced(lastDot + 1)).hasMatch()) {
        return name.length();
    }
    return lastDot;
}
} // namespace

NumberShift::Item NumberShift::parse(const File &file) {
    Item item;
    item.path = file.path;
    item.name = QFileInfo(file.path).fileName();

    // The letters in front of the first number may be repeated in front of the others (p021-p022)
    static const QRegularExpression groupRegex(QStringLiteral("(\\p{L}*)[0-9]+(?:-\\1?[0-9]+)*"));
    static const QRegularExpression numberRegex(QStringLiteral("[0-9]+"));
    static const QRegularExpression chapterRegex(QStringLiteral("[0-9]+(?:\\.[0-9]+)*")); // also 10.5
    QRegularExpressionMatch match;
    auto it = groupRegex.globalMatch(item.name.first(baseNameLength(item.name, file.isDir)));
    while (it.hasNext()) {
        match = it.next();
    }
    if (!match.hasMatch()) {
        item.error = tr("The name contains no number.");
        return item;
    }

    const qsizetype numberStart = match.capturedEnd(1);
    const QString group = item.name.sliced(numberStart, match.capturedEnd() - numberStart);
    QStringList numbers;
    for (const QRegularExpressionMatch &number : numberRegex.globalMatch(group)) {
        numbers.append(number.captured());
    }
    if (numbers.size() > 2) {
        item.error = tr("\"%1\" is not a single or double number.").arg(group);
        return item;
    }
    for (const QString &number : numbers) {
        if (number.length() > kMaxDigits) {
            item.error = tr("The number has too many digits.");
            return item;
        }
    }

    item.prefix = item.name.first(numberStart);
    item.series = QString(item.prefix).replace(chapterRegex, QStringLiteral("0"));
    for (const QRegularExpressionMatch &number : numberRegex.globalMatch(item.prefix)) {
        item.chapter.append(number.captured().toDouble());
    }
    item.suffix = item.name.sliced(match.capturedEnd());
    item.first = numbers[0].toLongLong();
    item.width = static_cast<int>(numbers[0].length());
    if (numbers.size() == 2) {
        item.second = numbers[1].toLongLong();
        item.width = std::max(item.width, static_cast<int>(numbers[1].length()));
    }
    return item;
}

// True if each chapter continues the numbering of the previous one, false if the numbering starts again
bool NumberShift::isNumberedThrough(const QList<Item> &seriesItems) {
    struct Range { qint64 lowest; qint64 highest; };
    std::map<QList<double>, Range> chapters;
    for (const Item &item : seriesItems) {
        const qint64 highest = std::max(item.first, item.second);
        Range &range = chapters.try_emplace(item.chapter, Range{item.first, highest}).first->second;
        range.lowest = std::min(range.lowest, item.first);
        range.highest = std::max(range.highest, highest);
    }

    const Range *previous = nullptr;
    for (const auto &[chapter, range] : chapters) {
        // The last page of a chapter may have the same number as the first one of the next (056a, 056b)
        if (previous && (range.lowest < previous->highest || range.lowest == previous->lowest)) return false;
        previous = &range;
    }
    return true;
}

QList<QPair<QString, QString>> NumberShift::findGaps(QList<Item> seriesItems, bool numberedThrough) {
    auto lowest = [](const Item &item) { return item.second >= 0 ? std::min(item.first, item.second) : item.first; };
    std::sort(seriesItems.begin(), seriesItems.end(), [&](const Item &a, const Item &b) {
        if (!numberedThrough && a.chapter != b.chapter) return a.chapter < b.chapter;
        return std::make_tuple(lowest(a), a.name) < std::make_tuple(lowest(b), b.name);
    });

    QList<QPair<QString, QString>> gaps;
    const Item *previous = nullptr; // the one with the highest number so far
    for (const Item &item : std::as_const(seriesItems)) {
        if (previous && !numberedThrough && item.chapter != previous->chapter) {
            previous = nullptr; // the numbering starts again
        }
        if (previous && lowest(item) > std::max(previous->first, previous->second) + 1) {
            gaps.append({previous->name, item.name});
        }
        if (!previous || std::max(item.first, item.second) >= std::max(previous->first, previous->second)) {
            previous = &item;
        }
    }
    return gaps;
}

NumberShift::NumberShift(const QList<File> &selectedFiles, const QList<File> &folderFiles) {
    for (const File &file : selectedFiles) {
        m_items.append(parse(file));
    }

    if (m_items.isEmpty()) return;

    const Item start = m_items.first();
    const bool hasSeries = start.error.isEmpty();
    const bool wholeSeries = (hasSeries && m_items.size() == 1);
    QSet<QString> selectedPaths;
    for (const Item &item : std::as_const(m_items)) {
        selectedPaths.insert(item.path);
    }

    QList<Item> seriesItems; // all of the series, also hidden ones
    for (const Item &item : std::as_const(m_items)) {
        if (hasSeries && item.error.isEmpty() && item.series == start.series) {
            seriesItems.append(item);
        }
    }
    for (const File &file : folderFiles) {
        const Item item = parse(file);
        if (!item.error.isEmpty() || selectedPaths.contains(item.path)) continue;
        const bool isInSeries = (hasSeries && item.series == start.series);
        if (isInSeries) {
            seriesItems.append(item);
        }
        if (wholeSeries && isInSeries && file.isVisible) {
            m_items.append(item);
        } else {
            int &width = m_untouchedWidths[item.series];
            width = std::max(width, item.width);
        }
    }

    const bool numberedThrough = isNumberedThrough(seriesItems);
    m_gaps = findGaps(seriesItems, numberedThrough);

    if (wholeSeries) {
        for (Item &item : m_items) {
            item.isShifted = (item.first >= start.first && (numberedThrough || item.chapter == start.chapter));
        }
        if (numberedThrough) {
            for (const Item &item : std::as_const(seriesItems)) {
                if (item.first < start.first) {
                    m_precedingItems.append(item);
                }
            }
        }
    }
}

int NumberShift::shiftedCount() const {
    return static_cast<int>(std::count_if(m_items.begin(), m_items.end(), [](const Item &item) { return item.isShifted; }));
}

QString NumberShift::firstName() const {
    return m_items.isEmpty() ? QString() : m_items.first().name;
}

// Describes the preceding file whose number is not lower than the new one, empty if there is none.
// The names of different chapters do not collide, so this would not be noticed otherwise.
QString NumberShift::overlapText(qint64 newNumber, bool inSameChapter) const {
    if (newNumber >= firstNumber()) return QString();

    const Item *higher = nullptr;
    for (const Item &item : m_precedingItems) {
        if ((item.chapter == m_items.first().chapter) != inSameChapter) continue;
        if (newNumber == item.first || newNumber == item.second) {
            return tr("\"%2\" already has the number %1.").arg(newNumber).arg(item.name);
        }
        if (std::max(item.first, item.second) > newNumber && !higher) {
            higher = &item;
        }
    }
    return higher ? tr("\"%1\" already has a higher number.").arg(higher->name) : QString();
}

NumberShift::Result NumberShift::shiftTo(qint64 newNumber) const {
    Result result;
    if (m_items.isEmpty()) return result;

    auto fail = [&](const Item &item, const QString &newName, const QString &reason) {
        if (!result.error.isEmpty()) return; // the first problem is enough
        if (m_items.size() == 1) {
            result.error = reason;
        } else if (newName.isEmpty()) {
            result.error = QStringLiteral("%1: %2").arg(item.name, reason);
        } else {
            result.error = QStringLiteral("%1 → %2: %3").arg(item.name, newName, reason);
        }
    };

    const qint64 delta = newNumber - firstNumber();
    auto shifted = [delta](const Item &item, qint64 number) { return item.isShifted ? number + delta : number; };

    // Digits needed by the highest number of each series
    QHash<QString, int> widths = m_untouchedWidths;
    for (const Item &item : m_items) {
        if (!item.error.isEmpty()) continue;
        const qint64 highest = std::max(shifted(item, item.first), item.second >= 0 ? shifted(item, item.second) : 0);
        int &width = widths[item.series];
        width = std::max(width, static_cast<int>(QString::number(highest).length()));
    }

    QStringList newNames;
    for (const Item &item : m_items) {
        QString newName;
        if (!item.error.isEmpty()) {
            fail(item, QString(), item.error);
        } else if (shifted(item, item.first) < 0 || (item.second >= 0 && shifted(item, item.second) < 0)) {
            fail(item, QString(), tr("The number would become negative."));
        } else {
            const int width = widths.value(item.series);
            newName = item.prefix + QString::number(shifted(item, item.first)).rightJustified(width, '0');
            if (item.second >= 0) {
                newName += '-' + QString::number(shifted(item, item.second)).rightJustified(width, '0');
            }
            newName += item.suffix;
        }
        newNames.append(newName);
    }
    result.newName = newNames.first();
    if (!result.error.isEmpty()) return result;

    QSet<QString> movingSources; // files that keep their name do not free it
    QHash<QString, int> targetUseCount;
    QStringList targets;
    for (int i = 0; i < m_items.size(); ++i) {
        const Item &item = m_items[i];
        targets.append(QDir::cleanPath(QFileInfo(item.path).absolutePath() + '/' + newNames[i]));
        targetUseCount[targets.last()]++;
        if (newNames[i] != item.name) {
            movingSources.insert(item.path);
            if (!item.isShifted) result.unshiftedCount++;
        }
    }
    if (movingSources.isEmpty()) return result;

    result.error = overlapText(newNumber, false);
    if (!result.error.isEmpty()) return result;

    const QFileInfo folder(QFileInfo(m_items.first().path).absolutePath());
    if (!folder.isWritable()) {
        result.error = tr("No write permission for this folder.");
        return result;
    }

    QList<QPair<QString, QString>> renames;
    for (int i = 0; i < m_items.size(); ++i) {
        const Item &item = m_items[i];
        if (newNames[i] == item.name) continue;
        if (!existsOnDisk(item.path)) {
            fail(item, QString(), tr("This file does not exist anymore."));
        } else if (!movingSources.contains(targets[i]) && existsOnDisk(targets[i])) {
            fail(item, newNames[i], tr("A file with this name already exists."));
        } else if (targetUseCount.value(targets[i]) > 1) {
            fail(item, newNames[i], tr("Several files would get this name."));
        } else if (newNames[i].toUtf8().length() > kMaxFileNameBytes) {
            fail(item, newNames[i], tr("The name is too long."));
        }
        if (!result.error.isEmpty()) return result;
        renames.append({item.path, targets[i]});
    }
    result.renames = renames; // only if all files can be renamed
    const QString overlap = overlapText(newNumber, true); // may be intended: 056a, 056b
    if (!overlap.isEmpty()) {
        result.warning = tr("Attention: %1").arg(overlap);
    }
    return result;
}

///////////////////////////////////////////////////////////////////////////////////////////////////

NumberShiftDialog::NumberShiftDialog(const NumberShift &numberShift, QWidget *parent)
    : QDialog(parent), m_numberShift(numberShift) {
    setWindowTitle(tr("Shift numbering"));

    auto createNameLabel = [this](const QString &text) {
        auto *label = new QLabel(text, this);
        label->setTextFormat(Qt::PlainText);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        return label;
    };

    m_editNumber = new QLineEdit(this);
    m_editNumber->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9]{0,%1}").arg(kMaxDigits)), this));
    m_labelNewName = createNameLabel(QString());
    m_labelUnshifted = new QLabel(this);
    m_labelUnshifted->hide();
    m_labelWarning = createNameLabel(QString());
    m_labelWarning->setWordWrap(true);
    m_labelWarning->hide();
    m_labelError = createNameLabel(QString());
    m_labelError->setWordWrap(true);
    m_labelError->hide();

    auto *form = new QFormLayout();
    form->addRow(tr("Old name:"), createNameLabel(m_numberShift.firstName()));
    form->addRow(tr("New number:"), m_editNumber);
    form->addRow(tr("New name:"), m_labelNewName);

    m_buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_buttonBox->button(QDialogButtonBox::Ok)->setText(tr("Rename"));
    connect(m_buttonBox, &QDialogButtonBox::accepted, this, &NumberShiftDialog::accept);
    connect(m_buttonBox, &QDialogButtonBox::rejected, this, &NumberShiftDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    if (m_numberShift.shiftedCount() > 1) {
        layout->addWidget(new QLabel(tr("and %n more file(s)", nullptr, m_numberShift.shiftedCount() - 1), this));
    }
    layout->addWidget(m_labelUnshifted);
    const QList<QPair<QString, QString>> gaps = m_numberShift.gaps();
    if (!gaps.isEmpty()) {
        QStringList lines;
        for (const auto &[before, after] : gaps.first(std::min<qsizetype>(gaps.size(), kMaxGapsShown))) {
            lines.append(tr("Discontinuity: %1 jumps to %2").arg(before, after));
        }
        if (gaps.size() > kMaxGapsShown) {
            lines.append(tr("and %n more discontinuities", nullptr, static_cast<int>(gaps.size() - kMaxGapsShown)));
        }
        auto *labelGaps = createNameLabel(lines.join('\n'));
        labelGaps->setObjectName(QStringLiteral("labelGaps"));
        layout->addWidget(labelGaps);
    }
    layout->addWidget(m_labelWarning);
    layout->addWidget(m_labelError);
    layout->addStretch();
    layout->addWidget(m_buttonBox);

    if (m_numberShift.hasFirstNumber()) {
        m_editNumber->setText(QString::number(m_numberShift.firstNumber()));
        m_editNumber->selectAll();
    } else {
        m_editNumber->setEnabled(false);
    }
    connect(m_editNumber, &QLineEdit::textChanged, this, &NumberShiftDialog::updatePreview);
    setMinimumWidth(360);
    adjustSize();
    updatePreview();
}

void NumberShiftDialog::updatePreview() {
    NumberShift::Result result;
    if (!m_editNumber->text().isEmpty() || !m_editNumber->isEnabled()) {
        result = m_numberShift.shiftTo(m_editNumber->text().toLongLong());
    }
    m_renames = result.renames;

    m_labelNewName->setText(result.newName.isEmpty() ? QStringLiteral("–") : result.newName);
    m_labelNewName->setStyleSheet(result.error.isEmpty() ? QString() : QStringLiteral("color: red;"));
    m_labelUnshifted->setText(tr("%n more file(s) only get the same notation", nullptr, result.unshiftedCount));
    m_labelUnshifted->setVisible(result.unshiftedCount > 0);
    m_labelWarning->setText(result.warning);
    m_labelWarning->setVisible(!result.warning.isEmpty());
    m_labelError->setText(result.error);
    m_labelError->setVisible(!result.error.isEmpty());
    m_buttonBox->button(QDialogButtonBox::Ok)->setEnabled(!m_renames.isEmpty());

    // Make room for the wrapped error text, the layout does not do this on its own
    layout()->activate();
    const int newWidth = std::max(width(), layout()->totalMinimumSize().width());
    resize(newWidth, std::max(height(), layout()->totalHeightForWidth(newWidth)));
}

void NumberShiftDialog::accept() {
    updatePreview(); // the folder may have changed since the last input
    if (!m_renames.isEmpty()) {
        QDialog::accept();
    }
}
