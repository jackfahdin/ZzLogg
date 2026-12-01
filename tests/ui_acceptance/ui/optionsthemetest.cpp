#include <QApplication>
#include <QComboBox>
#include <QGroupBox>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <ZzFluentUI/ZzColorPickerButton.h>
#include <ZzFluentUI/ZzColorPicker.h>

#include "configuration.h"
#include "highlighteredit.h"
#include "optionsdialog.h"
#include "recentfiles.h"
#include "savedsearches.h"
#include "storagecontext.h"

class OptionsThemeTest final : public QObject {
    Q_OBJECT

  private Q_SLOTS:
    void selectingHighlighterDoesNotEditIt()
    {
        Highlighter first("first", false, true, Qt::black, Qt::white);
        first.setVariateColors(false);
        first.setColorVariance(15);
        Highlighter second("second", true, true, Qt::red, Qt::yellow);
        second.setVariateColors(true);
        second.setColorVariance(80);
        second.setUseRegex(false);
        HighlighterEdit editor(first);
        editor.setHighlighter(first);
        QSignalSpy changes(&editor, &HighlighterEdit::changed);
        editor.setHighlighter(second);
        QCOMPARE(editor.highlighter().colorVariance(), 80);
        QCOMPARE(editor.highlighter().pattern(), QString("second"));
        QVERIFY(editor.highlighter().ignoreCase());
        QVERIFY(!editor.highlighter().useRegex());
        QCOMPARE(changes.count(), 0);
        editor.setHighlighter(first);
        QCOMPARE(editor.highlighter().colorVariance(), 15);
        QCOMPARE(changes.count(), 0);
        editor.variateColorsCheckBox->click();
        QCOMPARE(changes.count(), 1);
    }
    void accentChangesOnlyWhenPreferencesAreApplied()
    {
        auto& config = Configuration::get();
        const auto original = config;
        const auto restore = qScopeGuard( [&] { config = original; config.save(); } );
        qApp->setProperty( "zzlogg.fluentUi", true );
        QTemporaryDir dir;
        QVERIFY( dir.isValid() );
        QSettings input( dir.filePath( "input.ini" ), QSettings::IniFormat );
        config.saveToStorage( input );
        input.setValue( "view.accentColor", "#217a46" );
        config.retrieveFromStorage( input );
        config.save();

        {
            OptionsDialog cancelled;
            auto* picker = cancelled.findChild<ZzFluentUI::ZzColorPickerButton*>( "accentColorButton" );
            QVERIFY( picker );
            QCOMPARE( picker->selectedColor(), QColor( "#217a46" ) );
            QVERIFY( !picker->colorPicker()->isAlphaEnabled() );
            picker->setSelectedColor( QColor( "#9c42bf" ) );
            cancelled.reject();
        }
        OptionsDialog dialog;
        auto* picker = dialog.findChild<ZzFluentUI::ZzColorPickerButton*>( "accentColorButton" );
        QVERIFY( picker );
        QCOMPARE( picker->selectedColor(), QColor( "#217a46" ) );
        picker->setSelectedColor( QColor( "#9c42bf" ) );
        auto* language = dialog.findChild<QComboBox*>( "languageComboBox" );
        QVERIFY( language );
        config.setLanguage( language->currentData().toString() );
        QVERIFY( QMetaObject::invokeMethod( &dialog, "updateConfigFromDialog" ) );
        Configuration::getSynced();
        OptionsDialog reopened;
        auto* restoredPicker = reopened.findChild<ZzFluentUI::ZzColorPickerButton*>( "accentColorButton" );
        QVERIFY( restoredPicker );
        QCOMPARE( restoredPicker->selectedColor(), QColor( "#9c42bf" ) );
    }

    void showsOnlyTheModeOwnedByTheEntryPoint()
    {
        auto& config = Configuration::get();
        config.setUiThemeMode( UiThemeMode::System );
        qApp->setProperty( "zzlogg.fluentUi", false );
        OptionsDialog legacy;
        auto* legacyStyle = legacy.findChild<QGroupBox*>( QStringLiteral( "styleBox" ) );
        auto* legacyTheme = legacy.findChild<QGroupBox*>( QStringLiteral( "themeBox" ) );
        QVERIFY( legacyStyle );
        QVERIFY( legacyTheme );
        QVERIFY( !legacyStyle->isHidden() );
        QVERIFY( legacyTheme->isHidden() );

        qApp->setProperty( "zzlogg.fluentUi", true );
        OptionsDialog fluent;
        auto* fluentStyle = fluent.findChild<QGroupBox*>( QStringLiteral( "styleBox" ) );
        auto* fluentTheme = fluent.findChild<QGroupBox*>( QStringLiteral( "themeBox" ) );
        QVERIFY( fluentStyle );
        QVERIFY( fluentTheme );
        QVERIFY( fluentStyle->isHidden() );
        QVERIFY( !fluentTheme->isHidden() );
        auto* combo = fluent.findChild<QComboBox*>( QStringLiteral( "themeModeComboBox" ) );
        QVERIFY( combo );
        QCOMPARE( combo->count(), 2 );
        QCOMPARE( combo->itemData( 0 ).toInt(), static_cast<int>( UiThemeMode::Light ) );
        QCOMPARE( combo->itemData( 1 ).toInt(), static_cast<int>( UiThemeMode::Dark ) );
        QCOMPARE( combo->findData( static_cast<int>( UiThemeMode::System ) ), -1 );
        QCOMPARE( combo->currentData().toInt(), static_cast<int>( UiThemeMode::Light ) );
    }

    void fluentEntrySavesThemeWithoutOverwritingStyle()
    {
        auto& config = Configuration::get();
        config.setStyle( QStringLiteral( "Fusion" ) );
        config.setUiThemeMode( UiThemeMode::System );
        qApp->setProperty( "zzlogg.fluentUi", true );
        OptionsDialog dialog;
        auto* combo = dialog.findChild<QComboBox*>( QStringLiteral( "themeModeComboBox" ) );
        QVERIFY( combo );
        combo->setCurrentIndex( combo->findData( static_cast<int>( UiThemeMode::Light ) ) );
        auto* languageCombo
            = dialog.findChild<QComboBox*>( QStringLiteral( "languageComboBox" ) );
        QVERIFY( languageCombo );
        config.setLanguage( languageCombo->currentData().toString() );

        QVERIFY( QMetaObject::invokeMethod( &dialog, "updateConfigFromDialog" ) );
        QCOMPARE( config.uiThemeMode(), UiThemeMode::Light );
        QCOMPARE( config.style(), QStringLiteral( "Fusion" ) );
    }

    void legacyEntrySavesStyleWithoutOverwritingTheme()
    {
        auto& config = Configuration::get();
        config.setUiThemeMode( UiThemeMode::Dark );
        config.setUiAccentColor( QColor( "#217a46" ) );
        qApp->setProperty( "zzlogg.fluentUi", false );
        OptionsDialog initialDialog;
        auto* initialCombo
            = initialDialog.findChild<QComboBox*>( QStringLiteral( "styleComboBox" ) );
        QVERIFY( initialCombo );
        const auto style = initialCombo->itemText( 0 );
        QVERIFY( !style.isEmpty() );
        config.setStyle( style );

        OptionsDialog dialog;
        auto* hiddenAccent = dialog.findChild<ZzFluentUI::ZzColorPickerButton*>( "accentColorButton" );
        QVERIFY( hiddenAccent );
        hiddenAccent->setSelectedColor( QColor( "#9c42bf" ) );
        auto* combo = dialog.findChild<QComboBox*>( QStringLiteral( "styleComboBox" ) );
        QVERIFY( combo );
        combo->setCurrentIndex( 0 );
        auto* languageCombo
            = dialog.findChild<QComboBox*>( QStringLiteral( "languageComboBox" ) );
        QVERIFY( languageCombo );
        config.setLanguage( languageCombo->currentData().toString() );

        QVERIFY( QMetaObject::invokeMethod( &dialog, "updateConfigFromDialog" ) );
        QCOMPARE( config.style(), style );
        QCOMPARE( config.uiThemeMode(), UiThemeMode::Dark );
        QCOMPARE( config.uiAccentColor(), QColor( "#217a46" ) );
    }
};

int main( int argc, char* argv[] )
{
    QStandardPaths::setTestModeEnabled( true );
    QApplication app( argc, argv );
    app.setOrganizationName( QStringLiteral( "zzlogg-options-theme-test" ) );
    app.setApplicationName( QStringLiteral( "zzlogg-options-theme-test-20260830" ) );
    QTemporaryDir settingsDir;
    if ( !settingsDir.isValid() ) {
        return 1;
    }
    if ( !StorageContext::install(
             { StorageMode::CustomDirectory, settingsDir.path(),
               settingsDir.filePath( QStringLiteral( "storage.ini" ) ), true } ) ) {
        return 1;
    }
    Configuration::getSynced();
    SavedSearches::getSynced();
    RecentFiles::getSynced();

    OptionsThemeTest test;
    return QTest::qExec( &test, argc, argv );
}

#include "optionsthemetest.moc"
