// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>
#include <QStringList>

class CodeSyntax;
class QLineEdit;
class QTreeWidget;
class QComboBox;
class QPlainTextEdit;
class QLabel;
class QPushButton;
class QDialogButtonBox;

class SyntaxHighlightingDialog final : public QDialog {
    Q_OBJECT
public:
    SyntaxHighlightingDialog(const QString& language, const QString& fileName,
                             const QStringList& sample, QWidget* parent = nullptr);
    QString selectedLanguage() const;
    QString lightTheme() const;
    QString darkTheme() const;
protected:
    void changeEvent(QEvent* event) override;
private:
    void retranslateUi();
    void populateLanguages();
    void populateThemes(const QString& light, const QString& dark);
    void filterLanguages();
    void updatePreview();
    void paintPreview();
    void importResource(bool theme);
    QString exampleText() const;

    QString language_;
    QString fileName_;
    QStringList fileSample_;
    QStringList previewLines_;
    CodeSyntax* previewSyntax_;
    QLineEdit* search_;
    QTreeWidget* languages_;
    QComboBox* lightTheme_;
    QComboBox* darkTheme_;
    QComboBox* previewSource_;
    QComboBox* previewMode_;
    QPlainTextEdit* preview_;
    QLabel* heading_;
    QLabel* lightLabel_;
    QLabel* darkLabel_;
    QLabel* previewLabel_;
    QLabel* selectedLabel_;
    QLabel* resultLabel_;
    QLabel* importStatus_;
    QPushButton* importSyntax_;
    QPushButton* importTheme_;
    QPushButton* openDirectory_;
    QDialogButtonBox* buttons_;
    QPushButton* applyButton_;
    QPushButton* cancelButton_;
};
