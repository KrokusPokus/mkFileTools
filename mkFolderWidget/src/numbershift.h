#ifndef NUMBERSHIFT_H
#define NUMBERSHIFT_H

#include <QCoreApplication>
#include <QDialog>
#include <QList>
#include <QPair>
#include <QSet>
#include <QString>

class QDialogButtonBox;
class QLabel;
class QLineEdit;

// Shifts the numbering of files, e.g. "v01p021-022a.jpg" -> "v01p024-025a.jpg".
// Only the last group of digits in the name is changed. Two numbers joined by "-" are one group (double page).
class NumberShift {
    Q_DECLARE_TR_FUNCTIONS(NumberShift)

public:
    struct File {
        QString path;
        bool isDir = false;
    };

    // Files to rename: the given ones. If it is only one, all files of 'folderFiles' that continue its series, too
    // (same text before the number, same or higher number). The first file stays the first one.
    NumberShift(const QList<File> &selectedFiles, const QList<File> &folderFiles);

    struct Result {
        QString newName;                            // of the first file, empty if there is none
        QString error;                              // why renaming is not possible, empty if it is
        QList<QPair<QString, QString>> renames;     // old path -> new path, empty if there is an error
    };
    // Checks all files against the current state of the folder
    Result shiftTo(qint64 newNumber) const;

    int count() const { return static_cast<int>(m_items.size()); }
    QString firstName() const;
    bool hasFirstNumber() const { return !m_items.isEmpty() && m_items.first().error.isEmpty(); }
    qint64 firstNumber() const { return hasFirstNumber() ? m_items.first().first : 0; }

private:
    struct Item {
        QString path;
        QString name;
        QString prefix;     // text before the number
        QString suffix;     // text after the number, including the extension
        qint64 first = 0;
        qint64 second = -1; // of a double page
        int firstWidth = 0;
        int secondWidth = 0;
        QSet<int> paddedWidths; // numbers of this length are filled up with zeros in this series
        QString error;      // no usable number
    };
    static Item parse(const File &file);
    static QString numberText(const Item &item, qint64 number, int width);

    QList<Item> m_items;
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
    QLabel *m_labelError;
    QDialogButtonBox *m_buttonBox;
};

#endif // NUMBERSHIFT_H
