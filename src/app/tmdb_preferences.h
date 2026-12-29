#ifndef RATS_APP_TMDB_PREFERENCES_H
#define RATS_APP_TMDB_PREFERENCES_H

#include <QString>
#include <optional>

class QSettings;

namespace rats::app {

// User-specific metadata preferences. No credentials enter rats.json or the index.
struct TmdbPreferences {
    QString credential;
    bool enabled = false;
    bool automatic = false;
};

bool validTmdbCredential(const QString& credential);
bool tmdbPersistenceSupported();
std::optional<TmdbPreferences> loadTmdbPreferences(QSettings& settings);
bool saveTmdbPreferences(QSettings& settings, const TmdbPreferences& preferences);
bool forgetTmdbPreferences(QSettings& settings);

} // namespace rats::app

#endif
