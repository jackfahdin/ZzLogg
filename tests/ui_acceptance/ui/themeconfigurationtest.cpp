#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

#include "configuration.h"

class ThemeConfigurationTest final : public QObject {
    Q_OBJECT

  private Q_SLOTS:
    void persistsAccentAsOpaqueRgb_data()
    {
        QTest::addColumn<QString>( "stored" );
        QTest::addColumn<QString>( "expected" );
        QTest::newRow( "custom" ) << QStringLiteral( "#9c42bf" ) << QStringLiteral( "#9c42bf" );
        QTest::newRow( "transparent" ) << QStringLiteral( "#409c42bf" ) << QStringLiteral( "#9c42bf" );
        QTest::newRow( "invalid" ) << QStringLiteral( "broken" ) << QStringLiteral( "#0067c0" );
        QTest::newRow( "missing" ) << QString{} << QStringLiteral( "#0067c0" );
    }

    void persistsAccentAsOpaqueRgb()
    {
        QFETCH( QString, stored );
        QFETCH( QString, expected );
        QTemporaryDir dir;
        QVERIFY( dir.isValid() );
        QSettings input( dir.filePath( "input.ini" ), QSettings::IniFormat );
        if ( !stored.isEmpty() )
            input.setValue( "view.accentColor", stored );
        Configuration config;
        config.retrieveFromStorage( input );
        QSettings output( dir.filePath( "output.ini" ), QSettings::IniFormat );
        config.saveToStorage( output );
        QCOMPARE( output.value( "view.accentColor" ).toString(), expected );
    }

    void persistsIndependentSyntaxThemes()
    {
        QTemporaryDir dir;
        QSettings input(dir.filePath("input.ini"), QSettings::IniFormat);
        input.setValue("syntax.lightTheme", "Breeze Light");
        input.setValue("syntax.darkTheme", "Dracula");
        Configuration config;
        config.retrieveFromStorage(input);
        QSettings output(dir.filePath("output.ini"), QSettings::IniFormat);
        config.saveToStorage(output);
        QCOMPARE(output.value("syntax.lightTheme").toString(), QString("Breeze Light"));
        QCOMPARE(output.value("syntax.darkTheme").toString(), QString("Dracula"));
    }

    void readsAndWritesStableValues()
    {
        QTemporaryDir dir;
        QVERIFY( dir.isValid() );
        const auto path = dir.filePath( QStringLiteral( "config.ini" ) );
        QSettings settings( path, QSettings::IniFormat );

        Configuration written;
        written.setUiThemeMode( UiThemeMode::Dark );
        written.saveToStorage( settings );
        settings.sync();
        QCOMPARE( settings.value( QStringLiteral( "view.themeMode" ) ).toString(),
                  QStringLiteral( "dark" ) );

        Configuration loaded;
        loaded.retrieveFromStorage( settings );
        QCOMPARE( loaded.uiThemeMode(), UiThemeMode::Dark );
    }

    void normalizesInvalidValueToLegacySystemForRuntimeMigration()
    {
        QTemporaryDir dir;
        QVERIFY( dir.isValid() );
        QSettings settings( dir.filePath( QStringLiteral( "config.ini" ) ),
                            QSettings::IniFormat );
        settings.setValue( QStringLiteral( "view.themeMode" ), QStringLiteral( "sepia" ) );

        Configuration loaded;
        loaded.retrieveFromStorage( settings );
        QCOMPARE( loaded.uiThemeMode(), UiThemeMode::System );
        QCOMPARE( settings.value( QStringLiteral( "view.themeMode" ) ).toString(),
                  QStringLiteral( "system" ) );
    }

    void treatsMissingValueAsLegacySystemSentinel()
    {
        QTemporaryDir dir;
        QVERIFY( dir.isValid() );
        QSettings settings( dir.filePath( QStringLiteral( "config.ini" ) ),
                            QSettings::IniFormat );
        QVERIFY( !settings.contains( QStringLiteral( "view.themeMode" ) ) );

        Configuration loaded;
        loaded.retrieveFromStorage( settings );
        QCOMPARE( loaded.uiThemeMode(), UiThemeMode::System );
    }

    void readsEveryStableValue_data()
    {
        QTest::addColumn<QString>( "storedValue" );
        QTest::addColumn<UiThemeMode>( "expectedMode" );
        QTest::newRow( "system" ) << QStringLiteral( "system" ) << UiThemeMode::System;
        QTest::newRow( "light" ) << QStringLiteral( "light" ) << UiThemeMode::Light;
        QTest::newRow( "dark" ) << QStringLiteral( "dark" ) << UiThemeMode::Dark;
    }

    void readsEveryStableValue()
    {
        QFETCH( QString, storedValue );
        QFETCH( UiThemeMode, expectedMode );
        QTemporaryDir dir;
        QVERIFY( dir.isValid() );
        QSettings settings( dir.filePath( QStringLiteral( "config.ini" ) ),
                            QSettings::IniFormat );
        settings.setValue( QStringLiteral( "view.themeMode" ), storedValue );

        Configuration loaded;
        loaded.retrieveFromStorage( settings );
        QCOMPARE( loaded.uiThemeMode(), expectedMode );
    }
};

QTEST_MAIN( ThemeConfigurationTest )
#include "themeconfigurationtest.moc"
