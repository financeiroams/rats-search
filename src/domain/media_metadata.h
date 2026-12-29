#ifndef RATS_DOMAIN_MEDIA_METADATA_H
#define RATS_DOMAIN_MEDIA_METADATA_H

#include "domain/content.h"

#include <QJsonArray>
#include <QList>
#include <QString>

namespace rats::domain {

enum class MediaKind { Any, Movie, Tv };

struct MediaQuery {
    QString title;
    int year = 0;
    MediaKind kind = MediaKind::Any;
};

struct MediaMatch {
    QString title;
    QString originalTitle;
    QString overview;
    QString posterPath;
    int year = 0;
    int id = 0;
    MediaKind kind = MediaKind::Any;
};

// Conservative filename hint only; users can edit all three fields before searching.
MediaQuery mediaQueryFromName(const QString& name, ContentCategory category);
QList<MediaMatch> mediaMatchesFromJson(const QJsonArray& results, const MediaQuery& query);
// Return a candidate index only if the title/year disambiguate it uniquely.
int uniqueMediaMatch(const QList<MediaMatch>& matches, const MediaQuery& query);
bool validMediaPosterPath(const QString& path);

} // namespace rats::domain

#endif
