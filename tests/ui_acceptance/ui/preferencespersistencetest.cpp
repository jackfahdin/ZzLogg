#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

#include "configuration.h"
#include "shortcuts.h"

class PreferencesPersistenceTest final : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void searchColorsSurviveDiskReload()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("settings.ini");
        const QColor main("#7f123456"), quick("#c0885533");
        {
            QSettings settings(path, QSettings::IniFormat);
            Configuration written;
            written.setMainSearchBackColor(main);
            written.setQfBackColor(quick);
            written.saveToStorage(settings);
            settings.sync();
            QCOMPARE(settings.status(), QSettings::NoError);
        }
        QSettings settings(path, QSettings::IniFormat);
        Configuration loaded;
        loaded.retrieveFromStorage(settings);
        QCOMPARE(loaded.mainSearchBackColor(), main);
        QCOMPARE(loaded.qfBackColor(), quick);
        loaded.saveToStorage(settings);
        QCOMPARE(settings.value("regexpType.mainBackColor").toString(), main.name(QColor::HexArgb));
        QCOMPARE(settings.value("regexpType.quickfindBackColor").toString(), quick.name(QColor::HexArgb));
    }

    void missingOrInvalidColorsRestoreDefaults_data()
    {
        QTest::addColumn<bool>("invalid");
        QTest::newRow("missing") << false;
        QTest::newRow("invalid") << true;
    }
    void missingOrInvalidColorsRestoreDefaults()
    {
        QFETCH(bool, invalid);
        QTemporaryDir dir;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        if (invalid) {
            settings.setValue("regexpType.mainBackColor", "invalid-color");
            settings.setValue("regexpType.quickfindBackColor", "#xyz");
        }
        Configuration loaded, defaults;
        loaded.setMainSearchBackColor(QColor("#123456"));
        loaded.setQfBackColor(QColor("#885533"));
        loaded.retrieveFromStorage(settings);
        QCOMPARE(loaded.mainSearchBackColor(), defaults.mainSearchBackColor());
        QCOMPARE(loaded.qfBackColor(), defaults.qfBackColor());
    }

    void shortcutsReloadReplacesChangedAndDeletedEntries()
    {
        QTemporaryDir dir;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Configuration written, loaded;
        written.setShortcuts({{"mainwindow.open", {"Ctrl+Shift+O"}}, {"mainwindow.close", {"Ctrl+W"}}});
        written.saveToStorage(settings);
        loaded.retrieveFromStorage(settings);
        QVERIFY(loaded.shortcuts() == written.shortcuts());
        written.setShortcuts({{"mainwindow.open", {"Alt+O"}}});
        written.saveToStorage(settings);
        settings.sync();
        loaded.retrieveFromStorage(settings);
        QVERIFY(loaded.shortcuts() == written.shortcuts());
        written.setShortcuts({});
        written.saveToStorage(settings);
        loaded.retrieveFromStorage(settings);
        QVERIFY(loaded.shortcuts().empty());
    }

    void currentShortcutsOverrideLegacyAndMigrateOldActionName()
    {
        QTemporaryDir dir;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        settings.setValue("shortcuts.mapping", QVariantMap{
            {"mainwindow.open", QStringList{"Ctrl+O"}},
            {QString::fromStdString(ShortcutAction::LogViewJumpToButtom), QStringList{"Ctrl+End"}}});
        Configuration written;
        written.setShortcuts({{"mainwindow.open", {"Alt+O"}}});
        written.saveToStorage(settings);
        Configuration loaded;
        loaded.setShortcuts({{"stale.action", {"Ctrl+X"}}});
        loaded.retrieveFromStorage(settings);
        const auto shortcuts = loaded.shortcuts();
        QCOMPARE(shortcuts.size(), size_t(2));
        QCOMPARE(shortcuts.at("mainwindow.open"), QStringList{"Alt+O"});
        QCOMPARE(shortcuts.at(ShortcutAction::LogViewJumpToBottom), QStringList{"Ctrl+End"});
        QVERIFY(!settings.contains("shortcuts.mapping"));
        loaded.retrieveFromStorage(settings);
        QVERIFY(loaded.shortcuts() == shortcuts);
        loaded.saveToStorage(settings);
        loaded.retrieveFromStorage(settings);
        QVERIFY(loaded.shortcuts() == shortcuts);
    }

    void retiredScalingSettingsAreRemovedOnSave()
    {
        QTemporaryDir dir;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        settings.setValue("view.qtHiDpi", false);
        settings.setValue("view.scaleFactorRounding", 3);
        settings.setValue("view.language", "zh_CN");
        Configuration loaded;
        loaded.retrieveFromStorage(settings);
        loaded.saveToStorage(settings);
        QVERIFY(!settings.contains("view.qtHiDpi"));
        QVERIFY(!settings.contains("view.scaleFactorRounding"));
        QCOMPARE(settings.value("view.language").toString(), QString("zh_CN"));
    }
};
QTEST_MAIN(PreferencesPersistenceTest)
#include "preferencespersistencetest.moc"
