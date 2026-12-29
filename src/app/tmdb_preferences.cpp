#include "app/tmdb_preferences.h"

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dpapi.h>
#endif

namespace rats::app {
namespace {
const auto preferencesKey = QStringLiteral("tmdb/protectedPreferences");

#ifdef Q_OS_WIN
QByteArray protect(QByteArray& plain)
{
    DATA_BLOB input{static_cast<DWORD>(plain.size()), reinterpret_cast<BYTE*>(plain.data())};
    DATA_BLOB output{};
    if (!CryptProtectData(&input, L"Rats Search TMDB preferences", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &output))
        return {};
    QByteArray encrypted(reinterpret_cast<const char*>(output.pbData), output.cbData);
    LocalFree(output.pbData);
    return encrypted;
}

QByteArray unprotect(const QByteArray& encrypted)
{
    if (encrypted.isEmpty() || encrypted.size() > 65536)
        return {};
    DATA_BLOB input{static_cast<DWORD>(encrypted.size()),
                    reinterpret_cast<BYTE*>(const_cast<char*>(encrypted.constData()))};
    DATA_BLOB output{};
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &output))
        return {};
    QByteArray plain(reinterpret_cast<const char*>(output.pbData), output.cbData);
    SecureZeroMemory(output.pbData, output.cbData);
    LocalFree(output.pbData);
    return plain;
}
#endif
} // namespace

bool validTmdbCredential(const QString& credential)
{
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9._~-]+$"));
    return !credential.isEmpty() && credential.size() <= 4096 && pattern.match(credential).hasMatch();
}

bool tmdbPersistenceSupported()
{
#ifdef Q_OS_WIN
    return true;
#else
    return false; // Do not fall back to plaintext on other operating systems.
#endif
}

std::optional<TmdbPreferences> loadTmdbPreferences(QSettings& settings)
{
#ifdef Q_OS_WIN
    auto plain = unprotect(settings.value(preferencesKey).toByteArray());
    if (plain.isEmpty())
        return std::nullopt;
    const auto document = QJsonDocument::fromJson(plain);
    plain.fill('\0');
    if (!document.isObject())
        return std::nullopt;
    const auto object = document.object();
    TmdbPreferences preferences{object.value("credential").toString(),
                                object.value("enabled").toBool(),
                                object.value("automatic").toBool()};
    if (!validTmdbCredential(preferences.credential))
        return std::nullopt;
    preferences.automatic = preferences.enabled && preferences.automatic;
    return preferences;
#else
    Q_UNUSED(settings);
    return std::nullopt;
#endif
}

bool saveTmdbPreferences(QSettings& settings, const TmdbPreferences& preferences)
{
#ifdef Q_OS_WIN
    if (!validTmdbCredential(preferences.credential))
        return false;
    const QJsonObject object{{"credential", preferences.credential},
                             {"enabled", preferences.enabled},
                             {"automatic", preferences.enabled && preferences.automatic}};
    auto plain = QJsonDocument(object).toJson(QJsonDocument::Compact);
    const auto encrypted = protect(plain);
    plain.fill('\0');
    if (encrypted.isEmpty())
        return false;
    // DPAPI uses the current Windows account, not machine-wide protection.
    settings.setValue(preferencesKey, encrypted);
    settings.sync();
    return settings.status() == QSettings::NoError;
#else
    Q_UNUSED(settings);
    Q_UNUSED(preferences);
    return false;
#endif
}

bool forgetTmdbPreferences(QSettings& settings)
{
    settings.remove(preferencesKey);
    settings.sync();
    return settings.status() == QSettings::NoError;
}

} // namespace rats::app
