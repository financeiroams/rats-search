#include "domain/media_metadata.h"

#include <QDate>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>

namespace rats::domain {
namespace {

QString normalizedTitle(const QString& title)
{
    QString result;
    for (const QChar c : title.normalized(QString::NormalizationForm_D).toCaseFolded()) {
        if (c.isLetterOrNumber())
            result += c;
    }
    return result;
}

bool titleMatches(const MediaMatch& match, const MediaQuery& query)
{
    const auto title = normalizedTitle(query.title);
    return !title.isEmpty()
        && (title == normalizedTitle(match.title) || title == normalizedTitle(match.originalTitle));
}

int rankMatch(const MediaMatch& match, const MediaQuery& query)
{
    return (titleMatches(match, query) ? 4 : 0)
        + (query.year && query.year == match.year ? 2 : 0);
}

} // namespace

MediaQuery mediaQueryFromName(const QString& name, ContentCategory category)
{
    MediaQuery query;
    if (category == ContentCategory::Movie)
        query.kind = MediaKind::Movie;
    else if (category == ContentCategory::Series)
        query.kind = MediaKind::Tv;

    // Do not guess titles from a path or excessively long/complex names.
    if (name.contains('/') || name.contains('\\') || name.size() > 400)
        return query;

    QString title = name.trimmed();
    static const QRegularExpression extension(
        R"(\.(?:mkv|mp4|avi|mov|wmv|m4v|webm|ts|torrent)$)", QRegularExpression::CaseInsensitiveOption);
    title.remove(extension);
    title.replace('.', ' ');
    title.replace('_', ' ');
    title = title.simplified();

    // Find release suffixes first; this also identifies series episodes.
    static const QRegularExpression episode(
        R"(\s+(?:S\d{1,2}(?:E\d{1,3})?|\d{1,2}x\d{1,3}|season\s+\d{1,2}|temporada\s+\d{1,2})(?=\s|$|[.\-_\)\]]))",
        QRegularExpression::CaseInsensitiveOption);
    const auto episodeMatch = episode.match(title);
    if (episodeMatch.hasMatch()) {
        query.kind = MediaKind::Tv;
        title.truncate(episodeMatch.capturedStart());
    }

    static const QRegularExpression releaseTag(
        R"(\s+(?:[248][kK]|(?:480|576|720|1080|2160|4320)[pi]|BDRip|BRRip|Blu[ -]?Ray|WEB[ -]?(?:DL|Rip)|HDTV|DVDRip|HDR10|x26[45]|HEVC|AVC|H26[45]|Dual\s+[AÁ]udio)(?=\s|$|[\)\]\-]))",
        QRegularExpression::CaseInsensitiveOption);
    auto releaseMatch = releaseTag.match(title);
    if (releaseMatch.hasMatch())
        title.truncate(releaseMatch.capturedStart());

    // Prefer an explicit parenthesized/bracketed year; otherwise a terminal year
    // after a nonempty title. A movie title that itself starts with a year is retained.
    static const QRegularExpression yearSuffix(R"(\s+(?:\((\d{4})\)|\[(\d{4})\]|(\d{4}))\s*$)");
    auto yearMatch = yearSuffix.match(title);
    if (yearMatch.hasMatch() && yearMatch.capturedStart() > 0) {
        const auto yearText = !yearMatch.captured(1).isEmpty() ? yearMatch.captured(1)
            : !yearMatch.captured(2).isEmpty() ? yearMatch.captured(2) : yearMatch.captured(3);
        int year = yearText.toInt();
        if (year >= 1870 && year <= QDate::currentDate().year() + 3) {
            query.year = year;
            title.truncate(yearMatch.capturedStart());
        }
    }

    query.title = title.trimmed().left(160);
    return query;
}

bool validMediaPosterPath(const QString& path)
{
    static const QRegularExpression allowed(R"(^/[A-Za-z0-9_-]{1,150}\.(?:jpg|jpeg|png|webp)$)",
        QRegularExpression::CaseInsensitiveOption);
    return allowed.match(path).hasMatch();
}

QList<MediaMatch> mediaMatchesFromJson(const QJsonArray& results, const MediaQuery& query)
{
    QList<MediaMatch> matches;
    for (const auto& value : results) {
        const auto item = value.toObject();
        const auto type = item.value("media_type").toString();
        if (type != "movie" && type != "tv")
            continue;
        if (item.value("adult").toBool())
            continue;
        MediaMatch match;
        match.kind = type == "tv" ? MediaKind::Tv : MediaKind::Movie;
        if (query.kind != MediaKind::Any && query.kind != match.kind)
            continue;
        const bool tv = match.kind == MediaKind::Tv;
        match.id = item.value("id").toInt();
        match.title = item.value(tv ? "name" : "title").toString().left(300);
        match.originalTitle = item.value(tv ? "original_name" : "original_title").toString().left(300);
        match.overview = item.value("overview").toString().left(2500);
        const auto date = item.value(tv ? "first_air_date" : "release_date").toString();
        match.year = QDate::fromString(date, Qt::ISODate).year();
        const auto path = item.value("poster_path").toString();
        if (validMediaPosterPath(path))
            match.posterPath = path;
        if (match.id > 0 && !match.title.isEmpty())
            matches.append(match);
    }
    std::stable_sort(matches.begin(), matches.end(), [&query](const MediaMatch& a, const MediaMatch& b) {
        return rankMatch(a, query) > rankMatch(b, query);
    });
    return matches;
}

int uniqueMediaMatch(const QList<MediaMatch>& matches, const MediaQuery& query)
{
    int found = -1;
    for (qsizetype i = 0; i < matches.size(); ++i) {
        const auto& match = matches[i];
        if (!titleMatches(match, query) || (query.year > 0 && match.year != query.year))
            continue;
        if (found >= 0)
            return -1;
        found = static_cast<int>(i);
    }
    return found;
}

} // namespace rats::domain
