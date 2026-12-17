// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "github/GitHubAccount.h"

#include <QCoreApplication>
#include <QDir>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <memory>

#include "core/ProcessEnvironment.h"
#include "github/GitHubClient.h"

#ifndef PLUMACODE_GITHUB_CLIENT_ID
#define PLUMACODE_GITHUB_CLIENT_ID ""
#endif

namespace plumacode::github::account {

namespace {

QHash<QString, Token>& tokens() {
    static QHash<QString, Token> known;
    return known;
}

struct Testing {
    bool on = false;
    QString gh;
    QString git;
    std::optional<QString> clientId;
};

Testing& testing() {
    static Testing t;
    return t;
}

// `gh` where GUI apps do not have it in their PATH (macOS apps started from the Finder).
QString findGh() {
    if (testing().on) return testing().gh;
    QString found = QStandardPaths::findExecutable(QStringLiteral("gh"));
    if (!found.isEmpty()) return found;
    QStringList extra;
#if defined(Q_OS_WIN)
    extra << QStringLiteral("C:/Program Files/GitHub CLI") << QDir::homePath() + QStringLiteral("/AppData/Local/Programs/GitHub CLI");
#else
    extra << QStringLiteral("/opt/homebrew/bin") << QStringLiteral("/usr/local/bin") << QStringLiteral("/usr/bin")
          << QStringLiteral("/home/linuxbrew/.linuxbrew/bin") << QStringLiteral("/snap/bin");
#endif
    return QStandardPaths::findExecutable(QStringLiteral("gh"), extra);
}

QString gitProgram() {
    if (testing().on) return testing().git;
    return QStringLiteral("git");
}

// git, never asking anything (no terminal, no askpass, Git Credential Manager without windows).
QProcessEnvironment quietEnvironment() {
    QProcessEnvironment env = plumacode::systemEnvironment();
    env.remove(QStringLiteral("GIT_ASKPASS"));
    env.remove(QStringLiteral("SSH_ASKPASS"));
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    env.insert(QStringLiteral("GCM_INTERACTIVE"), QStringLiteral("never"));
    env.insert(QStringLiteral("GH_PROMPT_DISABLED"), QStringLiteral("1"));
    return env;
}

// Runs `program` with `input`; `done(ok, output)` on `context`, at most after `timeoutMs`.
void run(const QString& program, const QStringList& args, const QByteArray& input, QObject* context, int timeoutMs,
         std::function<void(bool ok, const QByteArray& out)> done) {
    if (program.isEmpty()) {
        QTimer::singleShot(0, context, [done] { done(false, {}); });
        return;
    }
    auto* process = new QProcess(context);
    process->setProcessEnvironment(quietEnvironment());
    auto finished = std::make_shared<bool>(false);
    auto end = [process, finished, done](bool ok) {
        if (*finished) return;
        *finished = true;
        const QByteArray out = ok ? process->readAllStandardOutput() : QByteArray();
        process->deleteLater();
        done(ok, out);
    };
    QObject::connect(process, &QProcess::finished, context, [end](int code, QProcess::ExitStatus status) {
        end(status == QProcess::NormalExit && code == 0);
    });
    QObject::connect(process, &QProcess::errorOccurred, context, [end](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) end(false);
    });
    QTimer::singleShot(timeoutMs, process, [process, end] {
        process->kill();
        end(false);
    });
    process->start(program, args);
    if (!input.isNull()) {
        process->write(input);
        process->closeWriteChannel();
    }
}

QHash<QByteArray, QString> credentialFields(const QByteArray& out) {
    QHash<QByteArray, QString> fields;
    for (const QByteArray& line : out.split('\n')) {
        const qsizetype eq = line.indexOf('=');
        if (eq > 0) fields.insert(line.left(eq), QString::fromUtf8(line.mid(eq + 1)).trimmed());
    }
    return fields;
}

QByteArray credentialInput(const QString& host, const QString& login = {}, const QString& token = {}) {
    QByteArray in = "protocol=https\nhost=" + host.toUtf8() + '\n';
    if (!login.isEmpty()) in += "username=" + login.toUtf8() + '\n';
    if (!token.isEmpty()) in += "password=" + token.toUtf8() + '\n';
    return in + '\n';
}

}  // namespace

std::optional<Token> known(const QString& host) {
    const auto it = tokens().constFind(host);
    if (it == tokens().cend()) return std::nullopt;
    return *it;
}

void remember(const QString& host, const Token& token) { tokens().insert(host, token); }

void forget(const QString& host, bool fromGit) {
    const std::optional<Token> token = known(host);
    tokens().remove(host);
    if (fromGit && token && token->source == QLatin1String("git")) {
        auto* context = QCoreApplication::instance();
        run(gitProgram(), {QStringLiteral("credential"), QStringLiteral("reject")}, credentialInput(host, token->login, token->value),
            context, 10000, [](bool, const QByteArray&) {});
    }
}

void find(const QString& host, QObject* context, std::function<void(std::optional<Token>)> done) {
    if (const auto token = known(host)) {
        QTimer::singleShot(0, context, [done, token] { done(token); });
        return;
    }
    if (!testing().on) {
        const bool dotCom = host == QLatin1String("github.com");
        for (const char* name : dotCom ? std::initializer_list<const char*>{"GH_TOKEN", "GITHUB_TOKEN"}
                                       : std::initializer_list<const char*>{"GH_ENTERPRISE_TOKEN", "GITHUB_ENTERPRISE_TOKEN"}) {
            const QString value = qEnvironmentVariable(name).trimmed();
            if (value.isEmpty()) continue;
            const Token token{value, QStringLiteral("environment"), {}};
            QTimer::singleShot(0, context, [done, token] { done(token); });
            return;
        }
    }
    QPointer<QObject> guard(context);
    auto fromGit = [host, guard, done] {
        if (!guard) return;
        run(gitProgram(), {QStringLiteral("credential"), QStringLiteral("fill")}, credentialInput(host), guard, 15000,
            [done](bool ok, const QByteArray& out) {
                const auto fields = credentialFields(out);
                const QString password = fields.value("password");
                if (!ok || password.isEmpty()) {
                    done(std::nullopt);
                    return;
                }
                done(Token{password, QStringLiteral("git"), fields.value("username")});
            });
    };
    run(findGh(), {QStringLiteral("auth"), QStringLiteral("token"), QStringLiteral("--hostname"), host}, QByteArray(), context, 10000,
        [done, fromGit](bool ok, const QByteArray& out) {
            const QString value = QString::fromUtf8(out).trimmed();
            if (ok && !value.isEmpty() && !value.contains(u' ')) {
                done(Token{value, QStringLiteral("gh"), {}});
                return;
            }
            fromGit();
        });
}

void store(const QString& host, const QString& login, const QString& token, QObject* context, std::function<void(bool ok)> done) {
    // Whether git has a helper at all: without one, `approve` does nothing and says nothing.
    QPointer<QObject> guard(context);
    run(gitProgram(), {QStringLiteral("config"), QStringLiteral("--get-all"), QStringLiteral("credential.helper")}, QByteArray(), context,
        10000, [guard, host, login, token, done](bool ok, const QByteArray& out) {
            if (!guard) return;
            if (!ok || out.trimmed().isEmpty()) {
                done(false);
                return;
            }
            run(gitProgram(), {QStringLiteral("credential"), QStringLiteral("approve")}, credentialInput(host, login, token), guard, 15000,
                [done](bool ok, const QByteArray&) { done(ok); });
        });
}

QString clientId() {
    if (testing().clientId) return *testing().clientId;
    return QStringLiteral(PLUMACODE_GITHUB_CLIENT_ID);
}

QString newTokenUrl(const QString& host) {
    return QStringLiteral("https://%1/settings/tokens/new?scopes=repo,read:org&description=PlumaCode").arg(host);
}

void setProgramsForTesting(const QString& gh, const QString& git) {
    testing().on = true;
    testing().gh = gh;
    testing().git = git;
}

void setClientIdForTesting(const QString& id) { testing().clientId = id; }

void forgetAllForTesting() { tokens().clear(); }

// DeviceFlow ---------------------------------------------------------------------------------

DeviceFlow::DeviceFlow(const QString& host, QObject* parent)
    : QObject(parent), host_(host), network_(new QNetworkAccessManager(this)), timer_(new QTimer(this)) {
    timer_->setSingleShot(true);
    connect(timer_, &QTimer::timeout, this, &DeviceFlow::poll);
}

QString DeviceFlow::webBase() const {
    const QString test = Client::apiBaseForTesting();
    return test.isEmpty() ? QStringLiteral("https://") + host_ : test;
}

namespace {

QNetworkRequest formRequest(const QString& url) {
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QByteArray("application/x-www-form-urlencoded"));
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader("User-Agent", "PlumaCode");
    request.setTransferTimeout(30000);
    return request;
}

}  // namespace

void DeviceFlow::start() {
    done_ = false;
    QUrlQuery form;
    form.addQueryItem(QStringLiteral("client_id"), clientId());
    form.addQueryItem(QStringLiteral("scope"), QStringLiteral("repo read:org"));
    QNetworkReply* reply = network_->post(formRequest(webBase() + QStringLiteral("/login/device/code")), form.query(QUrl::FullyEncoded).toUtf8());
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (done_) return;
        const QJsonObject json = QJsonDocument::fromJson(reply->readAll()).object();
        deviceCode_ = json.value(u"device_code").toString();
        if (deviceCode_.isEmpty()) {
            done_ = true;
            const QString why = json.value(u"error_description").toString();
            emit failed(why.isEmpty() ? QCoreApplication::translate("github", "GitHub could not be reached: %1").arg(reply->errorString()) : why);
            return;
        }
        interval_ = std::max(1, json.value(u"interval").toInt(5));
        emit codeReady(json.value(u"user_code").toString(), json.value(u"verification_uri").toString());
        timer_->start(interval_ * 1000);
    });
}

void DeviceFlow::cancel() {
    done_ = true;
    timer_->stop();
}

void DeviceFlow::poll() {
    if (done_) return;
    QUrlQuery form;
    form.addQueryItem(QStringLiteral("client_id"), clientId());
    form.addQueryItem(QStringLiteral("device_code"), deviceCode_);
    form.addQueryItem(QStringLiteral("grant_type"), QStringLiteral("urn:ietf:params:oauth:grant-type:device_code"));
    QNetworkReply* reply =
        network_->post(formRequest(webBase() + QStringLiteral("/login/oauth/access_token")), form.query(QUrl::FullyEncoded).toUtf8());
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (done_) return;
        const QJsonObject json = QJsonDocument::fromJson(reply->readAll()).object();
        const QString token = json.value(u"access_token").toString();
        if (!token.isEmpty()) {
            done_ = true;
            emit succeeded(token);
            return;
        }
        const QString error = json.value(u"error").toString();
        if (error == QLatin1String("authorization_pending") || (error.isEmpty() && reply->error() != QNetworkReply::NoError)) {
            timer_->start(interval_ * 1000);
            return;
        }
        if (error == QLatin1String("slow_down")) {
            interval_ = json.value(u"interval").toInt(interval_ + 5);
            timer_->start(interval_ * 1000);
            return;
        }
        done_ = true;
        if (error == QLatin1String("expired_token"))
            emit failed(QCoreApplication::translate("github", "The code expired before it was entered. Try again."));
        else if (error == QLatin1String("access_denied"))
            emit failed(QCoreApplication::translate("github", "The access was turned down on GitHub."));
        else
            emit failed(json.value(u"error_description").toString(error));
    });
}

}  // namespace plumacode::github::account
