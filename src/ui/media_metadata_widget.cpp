#include "ui/media_metadata_widget.h"
#include "ui/theme.h"
#include "app/tmdb_preferences.h"

#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QImageReader>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPixmapCache>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <memory>

using namespace rats::domain;

namespace {
constexpr qint64 maxResponse = 2 * 1024 * 1024;
constexpr auto logoUrl =
    "https://www.themoviedb.org/assets/v4/logos/v2/"
    "blue_short-8e7b30f73a4020692ccca9c88bafe5dcb6f8a62a4c6bc55cd9ba82bb2cd95f6c.svg";

QNetworkRequest requestFor(const QUrl& url)
{
    QNetworkRequest request(url);
    // Never follow redirects with a user-supplied credential.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(15000);
    return request;
}

bool successful(const QNetworkReply* reply)
{
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    return reply->error() == QNetworkReply::NoError && status >= 200 && status < 300;
}

// Bound all remote responses, including images. No torrent bytes are fetched.
std::shared_ptr<QByteArray> boundedBody(QNetworkReply* reply, QObject* owner)
{
    auto body = std::make_shared<QByteArray>();
    QObject::connect(reply, &QNetworkReply::readyRead, owner, [reply, body]() {
        const auto bytes = reply->readAll();
        if (bytes.size() > maxResponse - body->size()) {
            reply->abort();
            return;
        }
        body->append(bytes);
    });
    return body;
}

QLabel* plainLabel(const QString& text = {})
{
    auto* label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}
} // namespace

MediaMetadataWidget::MediaMetadataWidget(QWidget* parent) : QWidget(parent)
{
    network_ = new QNetworkAccessManager(this);
    debounce_ = new QTimer(this);
    debounce_->setSingleShot(true);
    debounce_->setInterval(450);
    connect(debounce_, &QTimer::timeout, this, &MediaMetadataWidget::search);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 4, 0, 8);
    layout->setSpacing(6);

    auto* header = new QHBoxLayout;
    auto* heading = new QLabel(tr("Movie / TV information"));
    heading->setObjectName("sectionTitle");
    header->addWidget(heading, 1);
    settingsButton_ = new QPushButton(tr("TMDB settings"));
    settingsButton_->setFlat(true);
    header->addWidget(settingsButton_);
    layout->addLayout(header);

    title_ = new QLineEdit;
    title_->setMaxLength(160);
    title_->setPlaceholderText(tr("Movie or series title"));
    layout->addWidget(title_);

    auto* filters = new QHBoxLayout;
    year_ = new QSpinBox;
    year_->setRange(0, QDate::currentDate().year() + 3);
    year_->setSpecialValueText(tr("Any year"));
    year_->setAccessibleName(tr("Release year"));
    filters->addWidget(year_);
    kind_ = new QComboBox;
    kind_->addItem(tr("Movie or series"), static_cast<int>(MediaKind::Any));
    kind_->addItem(tr("Movie"), static_cast<int>(MediaKind::Movie));
    kind_->addItem(tr("TV series"), static_cast<int>(MediaKind::Tv));
    filters->addWidget(kind_, 1);
    searchButton_ = new QPushButton(tr("Search TMDB"));
    filters->addWidget(searchButton_);
    layout->addLayout(filters);

    automatic_ = new QCheckBox(tr("Look up selected video titles automatically"));
    automatic_->setEnabled(false);
    layout->addWidget(automatic_);
    connect(automatic_, &QCheckBox::toggled, this, [this](bool enabled) {
        if (rememberCredential_ && metadataEnabled_ && rats::app::tmdbPersistenceSupported()) {
            QSettings settings(QStringLiteral("RatsSearch"), QStringLiteral("RatsSearch"));
            if (!rats::app::saveTmdbPreferences(settings, {credential_, metadataEnabled_, enabled}))
                status_->setText(tr("Unable to save TMDB preferences securely."));
        }
        if (enabled)
            scheduleAutomaticSearch();
        else
            debounce_->stop();
    });

    status_ = plainLabel(tr("Optional: configure TMDB to display posters."));
    status_->setObjectName("hintLabel");
    layout->addWidget(status_);
    matches_ = new QComboBox;
    matches_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    matches_->setMinimumContentsLength(14);
    matches_->hide();
    layout->addWidget(matches_);

    auto* details = new QHBoxLayout;
    details->setAlignment(Qt::AlignTop);
    poster_ = new QLabel;
    poster_->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
    poster_->setFixedWidth(126);
    poster_->hide();
    details->addWidget(poster_);
    auto* text = new QVBoxLayout;
    text->setAlignment(Qt::AlignTop);
    mediaTitle_ = plainLabel();
    mediaTitle_->setObjectName("sectionTitle");
    text->addWidget(mediaTitle_);
    overview_ = plainLabel();
    overview_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    text->addWidget(overview_);
    details->addLayout(text, 1);
    layout->addLayout(details);

    logo_ = new QLabel;
    logo_->hide();
    layout->addWidget(logo_, 0, Qt::AlignLeft);
    credit_ = plainLabel(tr("This product uses the TMDB API but is not endorsed or certified by TMDB."));
    credit_->setObjectName("hintLabel");
    credit_->hide();
    layout->addWidget(credit_);

    connect(settingsButton_, &QPushButton::clicked, this, &MediaMetadataWidget::configure);
    connect(searchButton_, &QPushButton::clicked, this, &MediaMetadataWidget::search);
    connect(title_, &QLineEdit::returnPressed, this, &MediaMetadataWidget::search);
    connect(matches_, qOverload<int>(&QComboBox::currentIndexChanged), this, &MediaMetadataWidget::displayMatch);
    // Manual edits must not leave a poster belonging to an older query.
    const auto edited = [this]() {
        debounce_->stop();
        cancelRequest();
        clearResults();
        status_->setText(metadataEnabled_ ? tr("Ready to search TMDB.")
                                           : tr("Optional: configure TMDB to display posters."));
    };
    connect(title_, &QLineEdit::textEdited, this, edited);
    connect(year_, qOverload<int>(&QSpinBox::valueChanged), this, edited);
    connect(kind_, qOverload<int>(&QComboBox::currentIndexChanged), this, edited);

    // Restore the user's prior choice without emitting a new lookup at startup.
    if (rats::app::tmdbPersistenceSupported()) {
        QSettings settings(QStringLiteral("RatsSearch"), QStringLiteral("RatsSearch"));
        if (const auto saved = rats::app::loadTmdbPreferences(settings)) {
            credential_ = saved->credential;
            metadataEnabled_ = saved->enabled;
            rememberCredential_ = true;
            const QSignalBlocker block(automatic_);
            automatic_->setEnabled(metadataEnabled_);
            automatic_->setChecked(saved->automatic);
            if (metadataEnabled_) {
                credit_->show();
                status_->setText(tr("Ready to search TMDB."));
            }
        }
    }
    hide();
}

void MediaMetadataWidget::configure()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("TMDB settings"));
    dialog.setObjectName(QStringLiteral("tmdbSettingsDialog"));
    // Use the same active theme as the main window. A scoped background rule
    // overrides the generic transparent QWidget rule for this top-level dialog.
    const auto& theme = rats::ui::Theme::instance();
    const auto background = theme.color(QLatin1String("bg")).name();
    const auto foreground = theme.color(QLatin1String("text")).name();
    const auto linkColor = theme.color(QLatin1String("link")).name();
    dialog.setStyleSheet(theme.styleSheet() + QStringLiteral(
        "\nQDialog#tmdbSettingsDialog { background-color: %1; color: %2; }\n")
        .arg(background, foreground));
    dialog.setAttribute(Qt::WA_StyledBackground, true);
    dialog.setMinimumWidth(440);
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(18, 18, 18, 18);
    layout->setSpacing(12);
    layout->addWidget(plainLabel(tr("Metadata is optional. TMDB receives the selected title, not the torrent hash, "
                                    "and your IP address as with any web request. Use only media you are authorized to access.")));
    auto* key = new QLineEdit;
    key->setEchoMode(QLineEdit::Password);
    key->setMaxLength(4096);
    key->setText(credential_.isEmpty() ? qEnvironmentVariable("TMDB_READ_ACCESS_TOKEN",
                               qEnvironmentVariable("TMDB_API_KEY")) : credential_);
    // Keep the credential field full width, even with longer translations.
    auto* keyLabel = plainLabel(tr("TMDB API key or read access token:"));
    keyLabel->setBuddy(key);
    key->setAccessibleName(keyLabel->text());
    layout->addWidget(keyLabel);
    layout->addWidget(key);
    const bool canRemember = rats::app::tmdbPersistenceSupported();
    layout->addWidget(plainLabel(canRemember
        ? tr("Your credential can be encrypted and remembered for this Windows account. Get an API key in your TMDB account.")
        : tr("Credentials are kept only for this session. Get an API key in your TMDB account.")));
    auto* link = new QLabel(QStringLiteral(
        "<a style=\"color: %1;\" href=\"https://www.themoviedb.org/settings/api\">TMDB API</a>")
        .arg(linkColor));
    link->setOpenExternalLinks(true);
    layout->addWidget(link);
    auto* remember = new QCheckBox(tr("Remember TMDB credential on this computer"));
    remember->setChecked(canRemember && rememberCredential_);
    if (canRemember)
        layout->addWidget(remember);
    else {
        remember->setParent(&dialog);
        remember->hide();
    }
    auto* enable = new QCheckBox(canRemember
        ? tr("Enable online metadata")
        : tr("Enable online metadata for this session"));
    enable->setChecked(metadataEnabled_);
    layout->addWidget(enable);
    auto* feedback = plainLabel();
    feedback->setStyleSheet(QStringLiteral("color: %1;").arg(theme.color(QLatin1String("danger")).name()));
    feedback->hide();
    layout->addWidget(feedback);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&, this]() {
        const auto candidate = key->text().trimmed();
        if ((!candidate.isEmpty() || enable->isChecked()) && !rats::app::validTmdbCredential(candidate)) {
            feedback->setText(tr("Enter a valid TMDB API key or read access token."));
            feedback->show();
            return;
        }
        if (canRemember) {
            QSettings settings(QStringLiteral("RatsSearch"), QStringLiteral("RatsSearch"));
            const bool saved = remember->isChecked() && !candidate.isEmpty()
                ? rats::app::saveTmdbPreferences(settings, {candidate, enable->isChecked(), automatic_->isChecked()})
                : rats::app::forgetTmdbPreferences(settings);
            if (!saved) {
                feedback->setText(tr("Unable to save TMDB preferences securely."));
                feedback->show();
                return;
            }
        }
        dialog.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(520, dialog.sizeHint().height());
    if (dialog.exec() != QDialog::Accepted)
        return;

    debounce_->stop();
    cancelRequest();
    const auto newCredential = key->text().trimmed();
    if (newCredential != credential_) {
        resultCache_.clear();
        posterCache_.clear();
        clearResults();
    }
    credential_ = newCredential;
    rememberCredential_ = canRemember && remember->isChecked();
    metadataEnabled_ = enable->isChecked() && rats::app::validTmdbCredential(credential_);
    automatic_->setEnabled(metadataEnabled_);
    if (!metadataEnabled_) {
        const QSignalBlocker block(automatic_);
        automatic_->setChecked(false);
        resultCache_.clear();
        posterCache_.clear();
        clearResults();
        logo_->hide();
        credit_->hide();
        status_->setText(tr("Optional: configure TMDB to display posters."));
        return;
    }
    credit_->show();
    loadAttributionLogo();
    status_->setText(tr("Ready to search TMDB."));
    if (automatic_->isChecked())
        scheduleAutomaticSearch();
}

void MediaMetadataWidget::setTorrent(const Torrent& torrent, const QString& language)
{
    if (torrent.hash == selectedHash_ && isVisible())
        return;
    clear();
    if (torrent.contentType != ContentType::Video || torrent.contentCategory == ContentCategory::XXX)
        return;
    selectedHash_ = torrent.hash;
    language_ = language;
    language_.replace('_', '-');
    if (language_.isEmpty())
        language_ = QStringLiteral("en");
    const auto query = mediaQueryFromName(torrent.name, torrent.contentCategory);
    title_->setText(query.title);
    year_->setValue(query.year);
    kind_->setCurrentIndex(kind_->findData(static_cast<int>(query.kind)));
    show();
    if (metadataEnabled_ && logo_->isHidden())
        loadAttributionLogo();
    if (metadataEnabled_ && automatic_->isChecked())
        scheduleAutomaticSearch();
}

void MediaMetadataWidget::clear()
{
    debounce_->stop();
    cancelRequest();
    clearResults();
    selectedHash_.clear();
    title_->clear();
    year_->setValue(0);
    kind_->setCurrentIndex(0);
    status_->setText(metadataEnabled_ ? tr("Ready to search TMDB.")
                                       : tr("Optional: configure TMDB to display posters."));
    hide();
}

void MediaMetadataWidget::cancelRequest()
{
    ++generation_;
    if (pending_) {
        auto* reply = pending_.data();
        pending_.clear();
        reply->abort();
    }
}

void MediaMetadataWidget::clearResults()
{
    const QSignalBlocker block(matches_);
    matches_->clear();
    matches_->hide();
    candidates_.clear();
    poster_->clear();
    poster_->hide();
    mediaTitle_->clear();
    overview_->clear();
}

void MediaMetadataWidget::scheduleAutomaticSearch()
{
    if (metadataEnabled_ && automatic_->isChecked() && !selectedHash_.isEmpty() && !title_->text().trimmed().isEmpty())
        debounce_->start();
}

void MediaMetadataWidget::search()
{
    debounce_->stop();
    if (selectedHash_.isEmpty())
        return;
    if (!metadataEnabled_) {
        configure();
        if (!metadataEnabled_)
            return;
        debounce_->stop();
    }

    MediaQuery query{ title_->text().trimmed(), year_->value(), static_cast<MediaKind>(kind_->currentData().toInt()) };
    if (query.title.isEmpty()) {
        status_->setText(tr("Enter a title before searching."));
        return;
    }
    cancelRequest();
    clearResults();
    const auto language = language_;
    const QString cacheKey = QString("%1|%2|%3|%4").arg(language, query.title)
        .arg(query.year).arg(static_cast<int>(query.kind));

    if (const auto cached = resultCache_.object(cacheKey)) {
        displayResults(*cached, query);
        return;
    }

    QUrl url("https://api.themoviedb.org/3/search/multi");
    QUrlQuery params;
    params.addQueryItem("query", query.title);
    params.addQueryItem("language", language);
    params.addQueryItem("include_adult", "false");
    params.addQueryItem("page", "1");
    // Version 3 keys are 32 hex digits; read-access tokens use Bearer auth.
    static const QRegularExpression apiKey(R"(^[0-9a-fA-F]{32}$)");
    const bool isApiKey = apiKey.match(credential_).hasMatch();
    if (isApiKey)
        params.addQueryItem("api_key", credential_);
    url.setQuery(params);
    auto request = requestFor(url);
    if (!isApiKey)
        request.setRawHeader("Authorization", "Bearer " + credential_.toUtf8());
    request.setRawHeader("Accept", "application/json");
    status_->setText(tr("Looking up title on TMDB..."));

    auto* reply = network_->get(request);
    const auto body = boundedBody(reply, this);
    pending_ = reply;
    const auto generation = generation_;
    connect(reply, &QNetworkReply::finished, this, [this, reply, body, generation, query, cacheKey]() {
        reply->deleteLater();
        if (generation != generation_)
            return;
        pending_.clear();
        if (!successful(reply)) {
            status_->setText(tr("TMDB lookup failed. Check your credentials or connection."));
            return;
        }
        QJsonParseError error;
        const auto json = QJsonDocument::fromJson(*body, &error);
        if (error.error != QJsonParseError::NoError || !json.isObject()
            || !json.object().value("results").isArray()) {
            status_->setText(tr("TMDB returned an invalid response."));
            return;
        }
        auto matches = mediaMatchesFromJson(json.object().value("results").toArray(), query);
        resultCache_.insert(cacheKey, new QList<MediaMatch>(matches));
        displayResults(matches, query);
    });
}

void MediaMetadataWidget::displayResults(const QList<MediaMatch>& matches, const MediaQuery& query)
{
    candidates_ = matches;
    if (candidates_.isEmpty()) {
        status_->setText(tr("No matching title. Try editing the title, year or type."));
        return;
    }
    const QSignalBlocker block(matches_);
    matches_->addItem(tr("Select the correct title"));
    for (const auto& match : candidates_) {
        const auto type = match.kind == MediaKind::Tv ? tr("TV series") : tr("Movie");
        matches_->addItem(QString("%1 (%2) — %3").arg(match.title,
            match.year ? QString::number(match.year) : QString("?"), type));
    }
    matches_->show();
    const auto best = uniqueMediaMatch(candidates_, query);
    if (best < 0) {
        status_->setText(tr("Check the titles and choose the correct match."));
        return;
    }
    matches_->setCurrentIndex(best + 1);
    displayMatch(best + 1);
}

void MediaMetadataWidget::displayMatch(int index)
{
    cancelRequest();
    poster_->clear();
    poster_->hide();
    mediaTitle_->clear();
    overview_->clear();
    if (index < 1 || index > candidates_.size()) {
        status_->setText(tr("Check the titles and choose the correct match."));
        return;
    }
    const auto& match = candidates_[index - 1];
    QString title = match.title;
    if (match.year)
        title += QString(" (%1)").arg(match.year);
    if (!match.originalTitle.isEmpty() && match.originalTitle != match.title)
        title += "\n" + match.originalTitle;
    mediaTitle_->setText(title);
    overview_->setText(match.overview.isEmpty() ? tr("No synopsis available.") : match.overview);
    status_->setText(tr("Metadata from TMDB (verify the selected title)."));
    if (validMediaPosterPath(match.posterPath))
        loadPoster(match.posterPath);
}

void MediaMetadataWidget::loadPoster(const QString& path)
{
    if (const auto cached = posterCache_.object(path)) {
        poster_->setPixmap(*cached);
        poster_->show();
        return;
    }
    // Poster requests go to TMDB's CDN; never send the API credential there.
    auto* reply = network_->get(requestFor(QUrl("https://image.tmdb.org/t/p/w342" + path)));
    const auto body = boundedBody(reply, this);
    pending_ = reply;
    const auto generation = generation_;
    connect(reply, &QNetworkReply::finished, this, [this, reply, body, generation, path]() {
        reply->deleteLater();
        if (generation != generation_)
            return;
        pending_.clear();
        if (!successful(reply))
            return;
        QBuffer buffer(body.get());
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer);
        const auto size = reader.size();
        if (!size.isValid() || size.width() > 4096 || size.height() > 4096)
            return;
        auto scaled = size.scaled(126, 190, Qt::KeepAspectRatio);
        reader.setScaledSize(scaled);
        const auto image = reader.read();
        if (image.isNull())
            return;
        const auto pixmap = QPixmap::fromImage(image);
        posterCache_.insert(path, new QPixmap(pixmap), static_cast<int>(image.sizeInBytes()));
        poster_->setPixmap(pixmap);
        poster_->show();
    });
}

void MediaMetadataWidget::loadAttributionLogo()
{
    QPixmap cached;
    if (QPixmapCache::find("rats:tmdb:logo", &cached)) {
        logo_->setPixmap(cached);
        logo_->show();
        return;
    }
    // The approved logo is hosted by TMDB; keep it separate from the API token.
    auto* reply = network_->get(requestFor(QUrl(logoUrl)));
    const auto body = boundedBody(reply, this);
    connect(reply, &QNetworkReply::finished, this, [this, reply, body]() {
        reply->deleteLater();
        if (!metadataEnabled_ || !successful(reply))
            return;
        QPixmap logo;
        if (!logo.loadFromData(*body, "SVG"))
            return;
        logo = logo.scaled(80, 26, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QPixmapCache::insert("rats:tmdb:logo", logo);
        logo_->setPixmap(logo);
        logo_->show();
    });
}
