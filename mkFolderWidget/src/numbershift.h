#ifndef NUMBERSHIFT_H
#define NUMBERSHIFT_H

#include <QCoreApplication>
#include <QDialog>
#include <QHash>
#include <QList>
#include <QPair>
#include <QString>

class QDialogButtonBox;
class QLabel;
class QLineEdit;

// Shifts the numbering of files, e.g. "v01p021-022a.jpg" -> "v01p024-025a.jpg".
// Only the last group of digits in the name is changed. Two numbers joined by "-" are one group (double page),
// "p021-p022" is one, too, and becomes "p021-022".
// Files belong to the same series if the text before the number only differs in its digits (c001_p, c002_p, ...), these
// digits are the chapter. All numbers of a series get as many digits as the highest one needs.
class NumberShift {
    Q_DECLARE_TR_FUNCTIONS(NumberShift)

public:
    struct File {
        QString path;
        bool isDir = false;
        bool isVisible = true;  // false: hidden by the filter, is not renamed
    };

    // Files to rename: the given ones. If it is only one, the visible rest of its series, too: files with the same or a
    // higher number are shifted, all others only get the same notation. If the numbering starts again in each chapter,
    // only files of the same chapter are shifted. The first file stays the first one.
    NumberShift(const QList<File> &selectedFiles, const QList<File> &folderFiles);

    struct Result {
        QString newName;                            // of the first file, empty if there is none
        QString error;                              // why renaming is not possible, empty if it is
        QString warning;                            // number already used in the same chapter, renaming is possible nevertheless
        QList<QPair<QString, QString>> renames;     // old path -> new path, empty if there is an error
        int unshiftedCount = 0;                     // files that only get the same notation
    };
    // Checks all files against the current state of the folder
    Result shiftTo(qint64 newNumber) const;

    // Gaps in the existing numbering of the series of the first file: names of the files before and after each gap
    QList<QPair<QString, QString>> gaps() const { return m_gaps; }

    int shiftedCount() const;
    QString firstName() const;
    bool hasFirstNumber() const { return !m_items.isEmpty() && m_items.first().error.isEmpty(); }
    qint64 firstNumber() const { return hasFirstNumber() ? m_items.first().first : 0; }

private:
    struct Item {
        QString path;
        QString name;
        QString prefix;     // text before the number
        QString series;     // prefix with placeholders for its digits
        QList<double> chapter; // numbers in the prefix
        QString suffix;     // text after the number, including the extension
        qint64 first = 0;
        qint64 second = -1; // of a double page
        int width = 0;      // digits of the (longer) number
        bool isShifted = true;
        QString error;      // no usable number
    };
    static Item parse(const File &file);
    static bool isNumberedThrough(const QList<Item> &seriesItems);
    static QList<QPair<QString, QString>> findGaps(QList<Item> seriesItems, bool numberedThrough);
    QString overlapText(qint64 newNumber, bool inSameChapter) const;

    QList<Item> m_items;
    QList<Item> m_precedingItems;           // files before the first one if the series is numbered through, also hidden ones
    QList<QPair<QString, QString>> m_gaps;
    QHash<QString, int> m_untouchedWidths;  // series -> digits in its files that are not renamed
};

class NumberShiftDialog : public QDialog {
    Q_OBJECT

public:
    explicit NumberShiftDialog(const NumberShift &numberShift, QWidget *parent = nullptr);
    QList<QPair<QString, QString>> renames() const { return m_renames; }
    void accept() override;

private:
    void updatePreview();

    NumberShift m_numberShift;
    QList<QPair<QString, QString>> m_renames;
    QLineEdit *m_editNumber;
    QLabel *m_labelNewName;
    QLabel *m_labelUnshifted;
    QLabel *m_labelWarning;
    QLabel *m_labelError;
    QDialogButtonBox *m_buttonBox;
};

#endif // NUMBERSHIFT_H
