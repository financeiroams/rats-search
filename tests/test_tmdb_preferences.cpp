#include "app/tmdb_preferences.h"

#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

using namespace rats::app;

class TestTmdbPreferences : public QObject {
    Q_OBJECT
private slots:
    void validatesCredential()
    {
        QVERIFY(validTmdbCredential("test-token._~-123"));
        QVERIFY(!validTmdbCredential(""));
        QVERIFY(!validTmdbCredential("contains spaces"));
        QVERIFY(!validTmdbCredential(QString(4097, 'a')));
    }

    void storesAndRestoresWithoutPlaintext()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("settings.ini");
        const QString credential = QStringLiteral("fake-test-tmdb-token-1234");
        {
            QSettings settings(path, QSettings::IniFormat);
            if (!tmdbPersistenceSupported()) {
                QVERIFY(!saveTmdbPreferences(settings, {credential, true, true}));
                QVERIFY(!loadTmdbPreferences(settings).has_value());
                QVERIFY(settings.allKeys().isEmpty());
                return;
            }
            QVERIFY(!loadTmdbPreferences(settings).has_value());
            QVERIFY(saveTmdbPreferences(settings, {credential, true, true}));
            const auto encrypted = settings.value("tmdb/protectedPreferences").toByteArray();
            QVERIFY(!encrypted.isEmpty());
            QVERIFY(!encrypted.contains(credential.toUtf8()));
        }
        { // A new settings instance simulates reopening the application.
            QSettings settings(path, QSettings::IniFormat);
            const auto restored = loadTmdbPreferences(settings);
            QVERIFY(restored.has_value());
            QCOMPARE(restored->credential, credential);
            QVERIFY(restored->enabled);
            QVERIFY(restored->automatic);
            QVERIFY(saveTmdbPreferences(settings, {credential, false, true}));
            const auto disabled = loadTmdbPreferences(settings);
            QVERIFY(disabled.has_value());
            QCOMPARE(disabled->credential, credential);
            QVERIFY(!disabled->enabled);
            QVERIFY(!disabled->automatic);
            QVERIFY(forgetTmdbPreferences(settings));
        }
        QSettings settings(path, QSettings::IniFormat);
        QVERIFY(!loadTmdbPreferences(settings).has_value());
        settings.setValue("tmdb/protectedPreferences", QByteArray("invalid ciphertext"));
        QVERIFY(!loadTmdbPreferences(settings).has_value());
    }
};

QTEST_APPLESS_MAIN(TestTmdbPreferences)
#include "test_tmdb_preferences.moc"
