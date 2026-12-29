#ifndef MEDIA_METADATA_WIDGET_H
#define MEDIA_METADATA_WIDGET_H

#include "domain/media_metadata.h"
#include "domain/torrent.h"

#include <QCache>
#include <QNetworkAccessManager>
#include <QPixmap>
#include <QPointer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QNetworkReply;
class QPushButton;
class QSpinBox;
class QTimer;

// Optional, UI-only metadata lookup. Never changes the torrent or its index.
class MediaMetadataWidget : public QWidget {
    Q_OBJECT
public:
    explicit MediaMetadataWidget(QWidget* parent = nullptr);
    void setTorrent(const rats::domain::Torrent& torrent, const QString& language);
    void clear();

private:
    void configure();
    void search();
    void clearResults();
    void cancelRequest();
    void scheduleAutomaticSearch();
    void displayResults(const QList<rats::domain::MediaMatch>& matches, const rats::domain::MediaQuery& query);
    void displayMatch(int index);
    void loadPoster(const QString& path);
    void loadAttributionLogo();

    QNetworkAccessManager* network_;
    QPointer<QNetworkReply> pending_;
    QTimer* debounce_;
    QLineEdit* title_;
    QSpinBox* year_;
    QComboBox* kind_;
    QCheckBox* automatic_;
    QPushButton* searchButton_;
    QPushButton* settingsButton_;
    QLabel* status_;
    QComboBox* matches_;
    QLabel* poster_;
    QLabel* mediaTitle_;
    QLabel* overview_;
    QLabel* credit_;
    QLabel* logo_;
    QString credential_; // Kept in memory; an optional DPAPI-encrypted copy is user-specific.
    QList<rats::domain::MediaMatch> candidates_;
    QCache<QString, QList<rats::domain::MediaMatch>> resultCache_{100};
    QCache<QString, QPixmap> posterCache_{8 * 1024 * 1024};
    QString selectedHash_;
    QString language_ = QStringLiteral("en");
    bool metadataEnabled_ = false;
    bool rememberCredential_ = true;
    quint64 generation_ = 0;
};

#endif
