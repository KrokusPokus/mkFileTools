#include "numbershift.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QVBoxLayout>

#include <algorithm>

namespace {
constexpr int kMaxDigits = 15;          // fits into qint64 with room for the shift
constexpr int kMaxFileNameBytes = 255;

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

bool hasLeadingZero(qint64 number, int width) {
    return width > 1 && QString::number(number).length() < width;
}
} // namespace

NumberShift::Item NumberShift::parse(const File &file) {
    Item item;
    item.path = file.path;
    item.name = QFileInfo(file.path).fileName();

    static const QRegularExpression groupRegex(QStringLiteral("[0-9]+(?:-[0-9]+)*"));
    QRegularExpressionMatch match;
    auto it = groupRegex.globalMatch(item.name.first(baseNameLength(item.name, file.isDir)));
    while (it.hasNext()) {
        match = it.next();
    }
    if (!match.hasMatch()) {
        item.error = tr("The name contains no number.");
        return item;
    }

    const QStringList numbers = match.captured().split('-');
    if (numbers.size() > 2) {
        item.error = tr("\"%1\" is not a single or double number.").arg(match.captured());
        return item;
    }
    for (const QString &number : numbers) {
        if (number.length() > kMaxDigits) {
            item.error = tr("The number has too many digits.");
            return item;
        }
    }

    item.prefix = item.name.first(match.capturedStart());
    item.suffix = item.name.sliced(match.capturedEnd());
    item.first = numbers[0].toLongLong();
    item.firstWidth = static_cast<int>(numbers[0].length());
    if (numbers.size() == 2) {
        item.second = numbers[1].toLongLong();
        item.secondWidth = static_cast<int>(numbers[1].length());
    }
    return item;
}

NumberShift::NumberShift(const QList<File> &selectedFiles, const QList<File> &folderFiles) {
    for (const File &file : selectedFiles) {
        m_items.append(parse(file));
    }

    QList<Item> folderItems;
    QHash<QString, QSet<int>> paddedWidths; // text before the number -> lengths of numbers with leading zeros
    for (const File &file : folderFiles) {
        const Item item = parse(file);
        if (!item.error.isEmpty()) continue;
        if (hasLeadingZero(item.first, item.firstWidth)) paddedWidths[item.prefix].insert(item.firstWidth);
        if (hasLeadingZero(item.second, item.secondWidth)) paddedWidths[item.prefix].insert(item.secondWidth);
        folderItems.append(item);
    }

    if (m_items.size() == 1 && m_items.first().error.isEmpty()) {
        const Item start = m_items.first();
        for (const Item &item : std::as_const(folderItems)) {
            if (item.path != start.path && item.prefix == start.prefix && item.first >= start.first) {
                m_items.append(item);
            }
        }
    }

    for (Item &item : m_items) {
        item.paddedWidths = paddedWidths.value(item.prefix);
    }
}

QString NumberShift::firstName() const {
    return m_items.isEmpty() ? QString() : m_items.first().name;
}

// Keeps the length of the number if it has leading zeros or other files of the series show that it would have them
QString NumberShift::numberText(const Item &item, qint64 number, int width) {
    const QString text = QString::number(number);
    return item.paddedWidths.contains(width) ? text.rightJustified(width, '0') : text;
}

NumberShift::Result NumberShift::shiftTo(qint64 newNumber) const {
    Result result;
    if (m_items.isEmpty()) return result;

    auto fail = [&](const Item &item, const QString &newName, const QString &reason) {
        if (!result.error.isEmpty()) return; // the first problem is enough
        if (count() == 1) {
            result.error = reason;
        } else if (newName.isEmpty()) {
            result.error = QStringLiteral("%1: %2").arg(item.name, reason);
        } else {
            result.error = QStringLiteral("%1 → %2: %3").arg(item.name, newName, reason);
        }
    };

    const qint64 delta = newNumber - firstNumber();
    QStringList newNames;
    for (const Item &item : m_items) {
        QString newName;
        if (!item.error.isEmpty()) {
            fail(item, QString(), item.error);
        } else if (item.first + delta < 0 || (item.second >= 0 && item.second + delta < 0)) {
            fail(item, QString(), tr("The number would become negative."));
        } else {
            newName = item.prefix + numberText(item, item.first + delta, item.firstWidth);
            if (item.second >= 0) {
                newName += '-' + numberText(item, item.second + delta, item.secondWidth);
            }
            newName += item.suffix;
        }
        newNames.append(newName);
    }
    result.newName = newNames.first();
    if (!result.error.isEmpty() || delta == 0) return result;

    QSet<QString> sources;
    QHash<QString, int> targetUseCount;
    QStringList targets;
    for (int i = 0; i < count(); ++i) {
        sources.insert(m_items[i].path);
        targets.append(QDir::cleanPath(QFileInfo(m_items[i].path).absolutePath() + '/' + newNames[i]));
        targetUseCount[targets.last()]++;
    }

    const QFileInfo folder(QFileInfo(m_items.first().path).absolutePath());
    if (!folder.isWritable()) {
        result.error = tr("No write permission for this folder.");
        return result;
    }

    QList<QPair<QString, QString>> renames;
    for (int i = 0; i < count(); ++i) {
        const Item &item = m_items[i];
        if (!existsOnDisk(item.path)) {
            fail(item, QString(), tr("This file does not exist anymore."));
        } else if (targetUseCount.value(targets[i]) > 1) {
            fail(item, newNames[i], tr("Several files would get this name."));
        } else if (!sources.contains(targets[i]) && existsOnDisk(targets[i])) {
            fail(item, newNames[i], tr("A file with this name already exists."));
        } else if (newNames[i].toUtf8().length() > kMaxFileNameBytes) {
            fail(item, newNames[i], tr("The name is too long."));
        }
        if (!result.error.isEmpty()) return result;
        renames.append({item.path, targets[i]});
    }
    result.renames = renames; // only if all files can be renamed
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
    if (m_numberShift.count() > 1) {
        layout->addWidget(new QLabel(tr("and %n more file(s)", nullptr, m_numberShift.count() - 1), this));
    }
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
