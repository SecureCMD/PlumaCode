// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GH-01: the GitHub account PlumaCode works as, with nothing to set up when there is one
// already: a token is looked for in GH_TOKEN / GITHUB_TOKEN, in the GitHub CLI (`gh auth
// token`) and in git's credential helper (the token git already pushes over HTTPS with). One
// given in PlumaCode (signing in with a code, or pasted) goes to git's credential helper (the
// system's keychain), never to the settings, and is kept in memory while the app runs.

#pragma once

#include <QObject>
#include <QString>

#include <functional>
#include <optional>

class QNetworkAccessManager;
class QTimer;

namespace plumacode::github::account {

struct Token {
    QString value;
    QString source;  // "environment", "gh", "git", "signin"
    QString login;   // when known
};

// The token known for `host` in this run (found or given), if any.
std::optional<Token> known(const QString& host);
void remember(const QString& host, const Token& token);
// Forgets it in this run (GitHub turned it down); `fromGit`: also from git's credential
// helper (`git credential reject`), so it is not found again.
void forget(const QString& host, bool fromGit = false);

// Looks for a token for `host`, in the background; `done` on `context`'s thread.
void find(const QString& host, QObject* context, std::function<void(std::optional<Token>)> done);
// Keeps `token` in git's credential helper for https://HOST (with `login` as the user name);
// `done(false)` when git has no helper that keeps it.
void store(const QString& host, const QString& login, const QString& token, QObject* context, std::function<void(bool ok)> done);

// GH-01: the OAuth app PlumaCode signs in with (its client ID, set when building); empty: no
// signing in with a code, only a pasted token.
QString clientId();
// Where to make a token by hand on `host`, with the scopes PlumaCode needs.
QString newTokenUrl(const QString& host);

// Tests: other programs instead of `gh` and `git` (empty: none), and no environment variables.
void setProgramsForTesting(const QString& gh, const QString& git);
void setClientIdForTesting(const QString& id);
void forgetAllForTesting();

// GitHub's device flow: a code for the person to enter at a page of GitHub, then a token.
class DeviceFlow : public QObject {
    Q_OBJECT

public:
    explicit DeviceFlow(const QString& host, QObject* parent = nullptr);
    void start();
    void cancel();

signals:
    void codeReady(const QString& userCode, const QString& verificationUrl);
    void succeeded(const QString& token);
    void failed(const QString& message);

private:
    void poll();
    QString webBase() const;

    QString host_;
    QNetworkAccessManager* network_ = nullptr;
    QTimer* timer_ = nullptr;
    QString deviceCode_;
    int interval_ = 5;
    bool done_ = false;
};

}  // namespace plumacode::github::account
