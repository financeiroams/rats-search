#include "domain/media_metadata.h"
#include <QJsonObject>
#include <QtTest>

using namespace rats::domain;

class TestMediaMetadata : public QObject {
    Q_OBJECT
private slots:
    void parsesReleaseNames()
    {
        auto movie = mediaQueryFromName("A Cidade Invisivel (2014) BDRip 1080p", ContentCategory::Movie);
        QCOMPARE(movie.title, QString("A Cidade Invisivel"));
        QCOMPARE(movie.year, 2014);
        QCOMPARE(static_cast<int>(movie.kind), static_cast<int>(MediaKind::Movie));

        auto series = mediaQueryFromName("Example.Show.S02E03.1080p.mkv", ContentCategory::Unknown);
        QCOMPARE(series.title, QString("Example Show"));
        QCOMPARE(static_cast<int>(series.kind), static_cast<int>(MediaKind::Tv));
        auto numericTitle = mediaQueryFromName("1917.2019.1080p.mkv", ContentCategory::Movie);
        QCOMPARE(numericTitle.title, QString("1917"));
        QCOMPARE(numericTitle.year, 2019);
        QVERIFY(mediaQueryFromName("folder/some-file.mp4", ContentCategory::Movie).title.isEmpty());
    }

    void distinguishesRemakes()
    {
        QJsonArray results{
            QJsonObject{{"id", 1}, {"media_type", "movie"}, {"title", "A Cidade"}, {"release_date", "1990-01-01"}, {"poster_path", "/one.jpg"}},
            QJsonObject{{"id", 2}, {"media_type", "movie"}, {"title", "A Cidade"}, {"release_date", "2014-01-01"}, {"poster_path", "/two.jpg"}},
            QJsonObject{{"id", 3}, {"media_type", "person"}, {"name", "A Cidade"}},
            QJsonObject{{"id", 4}, {"media_type", "movie"}, {"title", "A Cidade"}, {"adult", true}},
            QJsonObject{{"id", 5}, {"media_type", "tv"}, {"name", "A Cidade"}, {"first_air_date", "2014-01-01"}}
        };
        MediaQuery query{ "A Cidade", 2014, MediaKind::Movie };
        auto matches = mediaMatchesFromJson(results, query);
        QCOMPARE(matches.size(), qsizetype(2));
        const int selected = uniqueMediaMatch(matches, query);
        QVERIFY(selected >= 0);
        QCOMPARE(matches.at(selected).id, 2);
        query.year = 0;
        QCOMPARE(uniqueMediaMatch(matches, query), -1);
        query.year = 2000;
        QCOMPARE(uniqueMediaMatch(matches, query), -1);
        query.year = 2014;
        query.kind = MediaKind::Any;
        QCOMPARE(uniqueMediaMatch(mediaMatchesFromJson(results, query), query), -1);
    }

    void checksPosterPaths()
    {
        QVERIFY(validMediaPosterPath("/abc123_X.jpg"));
        QVERIFY(!validMediaPosterPath("https://other.example/poster.jpg"));
        QVERIFY(!validMediaPosterPath("/../abc.jpg"));
        QVERIFY(!validMediaPosterPath("/abc.svg"));
        QVERIFY(!validMediaPosterPath("/abc.jpg?secret=x"));
    }
};

QTEST_APPLESS_MAIN(TestMediaMetadata)
#include "test_media_metadata.moc"
