// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GH-01..GH-08 in the repository window, against a fake GitHub: a repository whose origin is on
// GitHub (git itself goes to a local bare repository, through url.*.insteadOf) shows "Pull
// Requests"; signing in with a token; the list; a pull request's conversation; commenting,
// replying, closing; commenting on lines and sending a review; merging; opening a pull request
// of a branch (pushed first) and checking one out.

#include <Scintilla.h>

#include <algorithm>


#include <QApplication>
#include <QDir>
#include <QInputDialog>
#include <QTemporaryDir>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QStatusBar>
#include <QTabWidget>
#include <QTest>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>

#include <functional>

#if defined(Q_OS_MACOS)
#include <malloc/malloc.h>
#elif defined(__GLIBC__)
#include <malloc.h>
#endif

#include "FakeGitHub.h"
#include "GitHubFixtures.h"
#include "GitTestRepo.h"
#include "app/SettingsStore.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/InfoBar.h"
#include "ui/MainWindow.h"
#include "ui/PullComments.h"
#include "git/GitRepository.h"
#include "github/GitHubAccount.h"
#include "github/GitHubClient.h"
#include "github/GitHubSession.h"
#include "ui/SystemNotice.h"
#include "ui/git/ActionsView.h"
#include "ui/git/RunWorkflowDialog.h"
#include "ui/git/DiffView.h"
#include "ui/git/GitHubDialogs.h"
#include "ui/git/GitSideBar.h"
#include "ui/git/PullRequestsView.h"
#include "ui/git/RepositoryWindow.h"

using namespace plumacode;
using namespace plumacode::github;
using namespace githubfixtures;

namespace {

void shot(QWidget* widget, const QString& name) {
    const QString dir = qEnvironmentVariable("PLUMACODE_SHOTS");
    if (!dir.isEmpty()) widget->grab().save(QDir(dir).filePath(name + QStringLiteral(".png")));
}

// When a dialog named `name` shows (they are modal: exec()), `act` answers it.
template <typename T>
void whenShown(const QString& name, std::function<void(T*)> act) {
    auto* timer = new QTimer;
    timer->setInterval(20);
    auto tries = std::make_shared<int>(0);
    QObject::connect(timer, &QTimer::timeout, [timer, name, act, tries] {
        for (QWidget* w : QApplication::topLevelWidgets()) {
            if (w->objectName() != name || !w->isVisible()) continue;
            if (T* d = qobject_cast<T*>(w)) {
                timer->stop();
                timer->deleteLater();
                act(d);
                return;
            }
        }
        if (++*tries > 500) {
            timer->stop();
            timer->deleteLater();
        }
    });
    timer->start();
}

// Bytes in use in the heap (-1: not known here). Unlike the process's memory, it does not
// depend on when the allocator gives freed pages back to the system.
qint64 heapInUse() {
#if defined(Q_OS_MACOS)
    malloc_statistics_t stats{};
    malloc_zone_statistics(nullptr, &stats);
    return qint64(stats.size_in_use);
#elif defined(__GLIBC__)
    return qint64(mallinfo2().uordblks);
#else
    return -1;
#endif
}

// GH-09: a document window that does not ask before closing.
class EditorWindow : public MainWindow {
protected:
    Answer askToSave(DocumentTab*) override { return Answer::Discard; }
};

}  // namespace

class TestGitHubWindow : public QObject {
    Q_OBJECT

    GitRepository* find(const QString& folder) {
        GitRepository* found = nullptr;
        bool done = false;
        GitRepository::find(folder, {}, this, [&](GitRepository* r, const QString&) {
            found = r;
            done = true;
        });
        [&] { QTRY_VERIFY_WITH_TIMEOUT(done, 10000); }();
        if (found) [&] { QTRY_VERIFY_WITH_TIMEOUT(found->loaded(), 10000); }();
        return found;
    }

    // main and feature/x on "origin", which is https://github.com/o/r.git for PlumaCode and a
    // bare repository for git.
    QString makeProject(GitTestRepo& t) {
        t.commit(QStringLiteral("src/a.cpp"), "a\nb\nc\nd\n", QStringLiteral("First"));
        t.git({"branch", "feature/x"});
        const QString bare = t.addRemote({QStringLiteral("main"), QStringLiteral("feature/x")});
        t.git({"remote", "set-url", "origin", "https://github.com/o/r.git"});
        t.git({"config", QStringLiteral("url.%1.insteadOf").arg(bare), "https://github.com/o/r.git"});
        return bare;
    }

    // The window of `repo`, signed in to the fake GitHub as "me".
    void signIn(RepositoryWindow& window) {
        QTRY_VERIFY_WITH_TIMEOUT(window.github(), 10000);
        QTRY_COMPARE(window.github()->state(), Session::State::SignedOut);
        window.showPullRequests();
        QVERIFY(window.pullRequestList()->signInButton()->isVisible());
        bool shown = false;
        whenShown<GitHubSignInDialog>(QStringLiteral("githubSignIn"), [&](GitHubSignInDialog* d) {
            shown = true;
            d->keepBox()->setChecked(false);
            d->tokenField()->setText(QStringLiteral("ghp_test"));
            QVERIFY(d->useTokenButton()->isEnabled());
            d->useTokenButton()->click();
        });
        window.pullRequestList()->signInButton()->click();
        QVERIFY(shown);
        QCOMPARE(window.github()->state(), Session::State::Ready);
        QCOMPARE(window.github()->login(), QStringLiteral("me"));
    }

private slots:
    void initTestCase() {
        if (!GitTestRepo::available()) QSKIP("git is not installed");
        account::setProgramsForTesting({}, {});
        RunFollower::setIntervalsForTesting(50, 10000);
    }

    void init() { account::forgetAllForTesting(); }

    void cleanup() {
        QList<QPointer<RepositoryWindow>> windows;
        for (QWidget* w : QApplication::topLevelWidgets())
            if (auto* r = qobject_cast<RepositoryWindow*>(w)) windows << r;
        for (const QPointer<RepositoryWindow>& w : windows) delete w.data();
        GitRepository::forgetAllForTesting();
        Client::setApiBaseForTesting({});
    }

    // GH-01..GH-05.
    void conversation() {
        FakeGitHub gh;
        Client::setApiBaseForTesting(gh.url());
        gh.on("GET /user", user(QStringLiteral("me")));
        QJsonObject mine = pullJson(9, QStringLiteral("Mine"), QStringLiteral("feature/y"));
        mine.insert(QStringLiteral("user"), user(QStringLiteral("me")));
        QJsonObject asked = pullJson(5, QStringLiteral("Asks me"), QStringLiteral("feature/z"));
        asked.insert(QStringLiteral("requested_reviewers"), QJsonArray{user(QStringLiteral("me"))});
        gh.on("GET /repos/o/r/pulls", QJsonArray{pullJson(7, QStringLiteral("Dark mode")), mine, asked});
        serveDetail(gh);

        GitTestRepo t;
        makeProject(t);
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.setAppearance(Theme::builtin(false), {}, 13);
        window.resize(1300, 800);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        // "Pull Requests" in the side bar: the remote is on GitHub.
        QTRY_VERIFY_WITH_TIMEOUT(window.sideBar()->itemFor(GitSideBar::Kind::PullRequests, {}), 10000);
        QCOMPARE(window.github()->repo().fullName(), QStringLiteral("o/r"));
        QCOMPARE(window.githubRemote(), QStringLiteral("origin"));
        signIn(window);

        // GH-02: the list, the one asking for my review first, then mine.
        QTreeWidget* list = window.pullRequestList()->list();
        QTRY_COMPARE(list->topLevelItemCount(), 3);
        QCOMPARE(list->topLevelItem(0)->text(0), QStringLiteral("#5"));
        QCOMPARE(list->topLevelItem(1)->text(0), QStringLiteral("#9"));
        QCOMPARE(list->topLevelItem(2)->text(0), QStringLiteral("#7"));
        QTRY_COMPARE(list->topLevelItem(2)->text(3), QStringLiteral("✓"));  // its checks
        QTRY_COMPARE(window.sideBar()->itemFor(GitSideBar::Kind::PullRequests, {})->text(1), QStringLiteral("3"));
        QVERIFY(gh.requests().first().headers.value("authorization") == "Bearer ghp_test");

        // GH-03: #7, its conversation.
        list->setCurrentItem(list->topLevelItem(2));
        PullRequestView* view = window.pullRequestView();
        QTRY_COMPARE(view->detail().pull.number, 7);
        QTRY_VERIFY(!view->loading());
        QVERIFY(view->titleLabel()->text().contains(QStringLiteral("Dark mode")));
        QVERIFY(view->stateLabel()->text().contains(QStringLiteral("feature/x")));
        const QString text = view->conversation()->toPlainText();
        QVERIFY2(text.contains(QStringLiteral("description")), qPrintable(text));
        QVERIFY(text.contains(QStringLiteral("Nice")));
        QVERIFY(text.contains(QStringLiteral("requested changes")));
        QVERIFY(text.contains(QStringLiteral("src/a.cpp:12")));
        QVERIFY(text.contains(QStringLiteral("resolved")));
        QVERIFY(text.contains(QStringLiteral("closed this")));
        QVERIFY(text.contains(QStringLiteral("added 2 commits")));
        QCOMPARE(view->commitList()->topLevelItemCount(), 2);
        QCOMPARE(view->fileList()->count(), 1);
        QCOMPARE(view->checkList()->topLevelItemCount(), 1);
        shot(&window, QStringLiteral("github-conversation"));

        // A link written in a comment does not pass for an action of PlumaCode.
        QVERIFY(!view->actionUrl(QStringLiteral("delete"), QStringLiteral("1")).toString().startsWith(QLatin1String("pr:")));

        // GH-04: a comment.
        gh.on("POST /repos/o/r/issues/7/comments", commentJson(3, QStringLiteral("me"), QStringLiteral("2026-12-02T10:00:00Z"), QStringLiteral("Looks good")));
        QVERIFY(!view->commentButton()->isEnabled());
        view->composer()->setPlainText(QStringLiteral("Looks good"));
        QVERIFY(view->commentButton()->isEnabled());
        view->commentButton()->click();
        QTRY_COMPARE(gh.requestsTo("POST /repos/o/r/issues/7/comments").size(), 1);
        QCOMPARE(gh.requestsTo("POST /repos/o/r/issues/7/comments").first().json().value(u"body").toString(), QStringLiteral("Looks good"));
        QTRY_VERIFY(view->composer()->toPlainText().isEmpty());

        // A reply in the thread on the code (from its link).
        gh.on("POST /repos/o/r/pulls/7/comments/100/replies", codeCommentJson(103, 53, 100, QStringLiteral("2026-12-02T11:00:00Z"), QStringLiteral("Done")));
        view->openLink(view->actionUrl(QStringLiteral("reply"), QStringLiteral("101")));
        QVERIFY(view->replyLabel()->isVisible());
        QVERIFY(view->replyLabel()->text().contains(QStringLiteral("src/a.cpp:12")));
        view->composer()->setPlainText(QStringLiteral("Done"));
        QCOMPARE(view->commentButton()->text(), QStringLiteral("&Reply"));
        view->commentButton()->click();
        QTRY_COMPARE(gh.requestsTo("POST /repos/o/r/pulls/7/comments/100/replies").size(), 1);  // to the thread's first
        QTRY_VERIFY(!view->replyLabel()->isVisible());

        // GH-05: closing it.
        gh.on("PATCH /repos/o/r/pulls/7", pullJson(7, QStringLiteral("Dark mode")));
        QCOMPARE(view->closeButton()->text(), QStringLiteral("C&lose"));
        view->closeButton()->click();
        QTRY_COMPARE(gh.requestsTo("PATCH /repos/o/r/pulls/7").size(), 1);
        QCOMPARE(gh.requestsTo("PATCH /repos/o/r/pulls/7").first().json().value(u"state").toString(), QStringLiteral("closed"));
    }

    // GH-09: the comments of the branch's pull request in the editor's margin.
    void commentsInEditor() {
        QTemporaryDir config;
        SettingsStore::setUserPathForTesting(config.filePath(QStringLiteral("settings.jsonc")));
        // Signed in already (in the repository window): the token is kept for the run.
        account::remember(QStringLiteral("github.com"), account::Token{QStringLiteral("ghp_test"), QStringLiteral("signin"), {}});
        FakeGitHub gh;
        Client::setApiBaseForTesting(gh.url());
        gh.on("GET /user", user(QStringLiteral("me")));
        gh.on("GET /repos/o/r/pulls", QJsonArray{pullJson(7, QStringLiteral("Dark mode"))});
        // The file at the head (abc123, which git does not have): a line was added since, above.
        gh.on("GET /repos/o/r/contents/src/a.cpp", QJsonObject{{QStringLiteral("content"), QString::fromLatin1(QByteArray("a\nb\nc\nd\n").toBase64())}});
        auto onLine = [](qint64 id, qint64 replyTo, int line, const QString& body) {
            QJsonObject o = codeCommentJson(id, 50, replyTo, QStringLiteral("2026-12-01T12:00:00Z"), body);
            o.insert(QStringLiteral("line"), line > 0 ? QJsonValue(line) : QJsonValue());
            return o;
        };
        QJsonObject left = onLine(300, 0, 3, QStringLiteral("Old side"));
        left.insert(QStringLiteral("side"), QStringLiteral("LEFT"));
        QJsonObject other = onLine(400, 0, 1, QStringLiteral("Another file"));
        other.insert(QStringLiteral("path"), QStringLiteral("src/b.cpp"));
        gh.on("GET /repos/o/r/pulls/7/comments", QJsonArray{onLine(100, 0, 2, QStringLiteral("Why?")), onLine(101, 100, 2, QStringLiteral("Because")),
                                                           onLine(200, 0, 4, QStringLiteral("Typo")), onLine(500, 0, 0, QStringLiteral("Outdated")),
                                                           left, other});
        auto thread = [](const QString& id, bool resolved, qint64 first) {
            return QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("isResolved"), resolved},
                               {QStringLiteral("comments"), QJsonObject{{QStringLiteral("nodes"), QJsonArray{QJsonObject{{QStringLiteral("databaseId"), first}}}}}}};
        };
        const QJsonObject threads{{QStringLiteral("data"), QJsonObject{{QStringLiteral("repository"), QJsonObject{{QStringLiteral("pullRequest"),
            QJsonObject{{QStringLiteral("reviewThreads"), QJsonObject{{QStringLiteral("nodes"), QJsonArray{thread(QStringLiteral("T1"), false, 100),
                                                                                                            thread(QStringLiteral("T2"), true, 200)}}}}}}}}}}};
        gh.on("POST /graphql", [threads](const FakeGitHub::Request& r) {
            if (r.json().value(u"query").toString().contains(QLatin1String("resolveReviewThread")))
                return FakeGitHub::Answer{200, R"({"data":{"resolveReviewThread":{"thread":{"id":"T1","isResolved":true}}}})", {}};
            return FakeGitHub::Answer{200, QJsonDocument(threads).toJson(QJsonDocument::Compact), {}};
        });

        GitTestRepo t;
        makeProject(t);
        t.git({"checkout", "-q", "feature/x"});
        t.write(QStringLiteral("src/a.cpp"), "a\nnew\nb\nc\nd\n");
        const QString path = QDir(t.path()).filePath(QStringLiteral("src/a.cpp"));
        EditorWindow w;
        w.resize(900, 600);
        w.show();
        QVERIFY(w.openFile(path));
        DocumentTab* tab = w.currentDocument();
        EditorView* editor = tab->editor();

        // The threads of this file on the right side, each on the line it is on now; the one
        // GitHub no longer places is counted.
        PullComments* comments = w.pullComments();
        QTRY_COMPARE_WITH_TIMEOUT(comments->placed().size(), 2, 10000);
        QCOMPARE(comments->pull().number, 7);
        QCOMPARE(comments->relativePath(), QStringLiteral("src/a.cpp"));
        QCOMPARE(comments->placed().at(0).line, 2);  // "b"
        QCOMPARE(comments->placed().at(0).thread.comments.size(), 2);
        QCOMPARE(comments->placed().at(1).line, 4);  // "d"
        QCOMPARE(comments->outdated(), 1);
        QVERIFY(editor->pullCommentMarginVisible());
        QCOMPARE(editor->send(SCI_MARKERGET, 2) & EditorView::kPullCommentMask, sptr_t(1) << EditorView::kPullComment);
        QCOMPARE(editor->send(SCI_MARKERGET, 4) & EditorView::kPullCommentMask, sptr_t(1) << EditorView::kPullCommentResolved);
        QCOMPARE(gh.requestsTo("GET /repos/o/r/pulls").first().query, QStringLiteral("state=open&head=o:feature/x"));
        shot(&w, QStringLiteral("github-editor-comments"));

        // Typing above moves them with their lines.
        editor->send(SCI_INSERTTEXT, 0, reinterpret_cast<sptr_t>("top\n"));
        QCOMPARE(comments->placed().at(0).line, 3);

        // The command shows the next comments under their line, and the bar acts on them.
        editor->send(SCI_GOTOPOS, 0);
        QAction* show = nullptr;
        for (QAction* a : w.findChildren<QAction*>())
            if (a->text() == QStringLiteral("Pull Request &Comments")) show = a;
        QVERIFY(show);
        show->trigger();
        QCOMPARE(editor->send(SCI_LINEFROMPOSITION, editor->send(SCI_GETCURRENTPOS)), 3);
        auto annotation = [editor](int line) {
            QByteArray text(int(editor->send(SCI_ANNOTATIONGETTEXT, line)), '\0');
            editor->send(SCI_ANNOTATIONGETTEXT, line, reinterpret_cast<sptr_t>(text.data()));
            return QString::fromUtf8(text);
        };
        QVERIFY2(annotation(3).contains(QStringLiteral("bea")) && annotation(3).contains(QStringLiteral("Why?")) &&
                 annotation(3).contains(QStringLiteral("Because")), qPrintable(annotation(3)));
        QVERIFY2(tab->infoBar()->text().contains(QStringLiteral("#7")) && tab->infoBar()->text().contains(QStringLiteral("1 of 2")),
                 qPrintable(tab->infoBar()->text()));
        QVERIFY(tab->infoBar()->actionTexts().contains(QStringLiteral("Resolve")));
        shot(&w, QStringLiteral("github-editor-thread"));

        // A reply: in the thread, at once.
        gh.on("POST /repos/o/r/pulls/7/comments/100/replies", codeCommentJson(102, 50, 100, QStringLiteral("2026-12-02T11:00:00Z"), QStringLiteral("Done now")));
        QTimer::singleShot(50, [] {
            for (QWidget* widget : QApplication::topLevelWidgets())
                if (auto* d = qobject_cast<QInputDialog*>(widget); d && d->isVisible()) {
                    d->setTextValue(QStringLiteral("Done now"));
                    d->accept();
                }
        });
        QVERIFY(tab->infoBar()->trigger(QStringLiteral("Reply…")));
        QTRY_COMPARE(gh.requestsTo("POST /repos/o/r/pulls/7/comments/100/replies").size(), 1);
        QCOMPARE(gh.requestsTo("POST /repos/o/r/pulls/7/comments/100/replies").first().json().value(u"body").toString(), QStringLiteral("Done now"));
        QTRY_VERIFY2(annotation(3).contains(QStringLiteral("Done now")), qPrintable(annotation(3)));

        // Resolving it: its mark turns grey, the bar offers to open it again.
        QVERIFY(tab->infoBar()->trigger(QStringLiteral("Resolve")));
        QTRY_COMPARE(editor->send(SCI_MARKERGET, 3) & EditorView::kPullCommentMask, sptr_t(1) << EditorView::kPullCommentResolved);
        QTRY_VERIFY(tab->infoBar()->actionTexts().contains(QStringLiteral("Unresolve")));
        QVERIFY(annotation(3).contains(QStringLiteral("(resolved)")));

        // Next: the other line; Esc closes.
        QVERIFY(tab->infoBar()->trigger(QStringLiteral("Next")));
        QVERIFY(annotation(5).contains(QStringLiteral("Typo")));
        QVERIFY(annotation(3).isEmpty());
        QTest::keyClick(editor, Qt::Key_Escape);
        QVERIFY(annotation(5).isEmpty());

        // Turned off: no marks, no margin.
        QVERIFY(w.settings()->setValue({QStringLiteral("gitPullRequestComments")}, false));
        QTRY_VERIFY(!editor->pullCommentMarginVisible());
        QCOMPARE(editor->send(SCI_MARKERGET, 3) & EditorView::kPullCommentMask, 0);
    }

    // GH-07, GH-08: comments on lines, a review, merging.
    void reviewAndMerge() {
        FakeGitHub gh;
        gh.on("GET /repos/o/r/actions/workflows", workflowsJson());
        Client::setApiBaseForTesting(gh.url());
        gh.on("GET /user", user(QStringLiteral("me")));
        gh.on("GET /repos/o/r/pulls", QJsonArray{pullJson(7, QStringLiteral("Dark mode"))});
        serveDetail(gh);
        GitTestRepo t;
        makeProject(t);
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.setAppearance(Theme::builtin(false), {}, 13);
        window.resize(1300, 800);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        signIn(window);
        QTreeWidget* list = window.pullRequestList()->list();
        QTRY_COMPARE(list->topLevelItemCount(), 1);
        list->setCurrentItem(list->topLevelItem(0));
        PullRequestView* view = window.pullRequestView();
        QTRY_COMPARE(view->detail().pull.number, 7);
        QTRY_VERIFY(!view->loading());

        // The file's diff, with the thread on line 12 under its line.
        view->showFile(QStringLiteral("src/a.cpp"), 11);
        QCOMPARE(view->tabs()->currentIndex(), 2);
        DiffView* diff = view->fileDiff();
        const int added = diff->viewLineOf(true, 11);  // "+c"
        QVERIFY(added > 0);
        QCOMPARE(diff->lineInfo(added).kind, '+');
        const int removed = diff->viewLineOf(false, 11);  // "-b"
        QCOMPARE(diff->lineInfo(removed).kind, '-');

        // A comment on the added line, kept for the review.
        whenShown<LineCommentDialog>(QStringLiteral("lineComment"), [](LineCommentDialog* d) {
            d->bodyField()->setPlainText(QStringLiteral("Rename it"));
            d->addButton()->click();
        });
        view->addLineComment(added, added);
        QCOMPARE(view->pendingReview().size(), 1);
        QCOMPARE(view->pendingReview().first().line, 11);
        QCOMPARE(view->pendingReview().first().side, QStringLiteral("RIGHT"));
        QCOMPARE(view->pendingReview().first().startLine, 0);
        // And one on the removed line alone: on the old version.
        whenShown<LineCommentDialog>(QStringLiteral("lineComment"), [](LineCommentDialog* d) {
            d->bodyField()->setPlainText(QStringLiteral("Keep this"));
            d->addButton()->click();
        });
        view->addLineComment(removed, removed);
        QCOMPARE(view->pendingReview().size(), 2);
        QCOMPARE(view->pendingReview().last().side, QStringLiteral("LEFT"));
        QCOMPARE(view->pendingReview().last().line, 11);
        shot(&window, QStringLiteral("github-review"));

        // Sent, asking for changes.
        gh.on("POST /repos/o/r/pulls/7/reviews", QJsonObject{{QStringLiteral("id"), 60}});
        whenShown<SubmitReviewDialog>(QStringLiteral("submitReview"), [](SubmitReviewDialog* d) {
            QVERIFY(d->changesButton()->isEnabled());  // not my own pull request
            d->changesButton()->setChecked(true);
            d->bodyField()->setPlainText(QStringLiteral("A few things"));
            d->findChild<QPushButton*>(QStringLiteral("submitReviewButton"))->click();
        });
        view->reviewButton()->click();
        QTRY_COMPARE(gh.requestsTo("POST /repos/o/r/pulls/7/reviews").size(), 1);
        const QJsonObject review = gh.requestsTo("POST /repos/o/r/pulls/7/reviews").first().json();
        QCOMPARE(review.value(u"event").toString(), QStringLiteral("REQUEST_CHANGES"));
        QCOMPARE(review.value(u"body").toString(), QStringLiteral("A few things"));
        QCOMPARE(review.value(u"comments").toArray().size(), 2);
        QTRY_VERIFY(view->pendingReview().isEmpty());

        // GH-07: resolving a thread (GraphQL).
        // (The detail read again after the review asks GraphQL too: the mutation is looked for.)
        auto unresolved = [&gh] {
            for (const FakeGitHub::Request& r : gh.requestsTo("POST /graphql"))
                if (r.json().value(u"query").toString().contains(QLatin1String("unresolveReviewThread")) &&
                    r.json().value(u"variables").toObject().value(u"id").toString() == QLatin1String("T_1"))
                    return true;
            return false;
        };
        QVERIFY(!unresolved());
        view->openLink(view->actionUrl(QStringLiteral("unresolve"), QStringLiteral("T_1")));
        QTRY_VERIFY(unresolved());

        // GH-08: squash and merge, deleting the branch.
        gh.on("GET /repos/o/r", QJsonObject{{QStringLiteral("default_branch"), QStringLiteral("main")},
                                            {QStringLiteral("allow_merge_commit"), true},
                                            {QStringLiteral("allow_squash_merge"), true},
                                            {QStringLiteral("allow_rebase_merge"), false}});
        gh.on("GET /repos/o/r/branches", QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("main")}}});
        gh.on("PUT /repos/o/r/pulls/7/merge", QJsonObject{{QStringLiteral("merged"), true}, {QStringLiteral("sha"), QStringLiteral("m3rg3")}});
        gh.on("DELETE /repos/o/r/git/refs/heads/feature/x", QJsonObject{}, 204);
        whenShown<MergePullRequestDialog>(QStringLiteral("mergePullRequest"), [](MergePullRequestDialog* d) {
            QCOMPARE(d->methodBox()->count(), 2);  // no rebase in this repository
            d->methodBox()->setCurrentIndex(1);
            QCOMPARE(d->method(), QStringLiteral("squash"));
            QCOMPARE(d->commitTitle(), QStringLiteral("Dark mode (#7)"));
            d->deleteBox()->setChecked(true);
            d->findChild<QPushButton*>(QStringLiteral("mergeButton"))->click();
        });
        QVERIFY(view->mergeButton()->isEnabled());
        view->mergeButton()->click();
        QTRY_COMPARE(gh.requestsTo("PUT /repos/o/r/pulls/7/merge").size(), 1);
        const QJsonObject merge = gh.requestsTo("PUT /repos/o/r/pulls/7/merge").first().json();
        QCOMPARE(merge.value(u"merge_method").toString(), QStringLiteral("squash"));
        QCOMPARE(merge.value(u"sha").toString(), QStringLiteral("abc123"));
        QTRY_COMPARE(gh.requestsTo("DELETE /repos/o/r/git/refs/heads/feature/x").size(), 1);

        // DP-01: the merge's commit is followed: first no run yet, then one running, in the
        // status bar; a click shows it in Actions with its jobs; then it is done.
        QToolButton* status = window.actionsStatus();
        QTRY_VERIFY(status->isVisible());
        QVERIFY(status->text().contains(QLatin1String("Waiting")));
        QVERIFY(window.runFollower()->following());
        QCOMPARE(window.runFollower()->sha(), QStringLiteral("m3rg3"));
        QCOMPARE(window.runFollower()->branch(), QStringLiteral("develop"));
        QString state = QStringLiteral("in_progress");
        gh.on("GET /repos/o/r/actions/runs", [&state](const FakeGitHub::Request&) {
            const QJsonObject run = runJson(5, QStringLiteral("CI"), state, state == QLatin1String("completed") ? QStringLiteral("success") : QString());
            return FakeGitHub::Answer{200, QJsonDocument(runsJson({run})).toJson(QJsonDocument::Compact), {}};
        });
        gh.on("GET /repos/o/r/actions/runs/5", [&state](const FakeGitHub::Request&) {
            const QJsonObject run = runJson(5, QStringLiteral("CI"), state, state == QLatin1String("completed") ? QStringLiteral("success") : QString());
            return FakeGitHub::Answer{200, QJsonDocument(run).toJson(QJsonDocument::Compact), {}};
        });
        gh.on("GET /repos/o/r/actions/runs/5/jobs", jobsJson(5));
        QTRY_VERIFY(status->text().contains(QLatin1String("1 of 1 running")));
        QVERIFY(status->text().contains(QLatin1String("develop")));
        QVERIFY(gh.requestsTo("GET /repos/o/r/actions/runs").last().query.contains(QLatin1String("head_sha=m3rg3")));
        QVERIFY(window.sideBar()->itemFor(GitSideBar::Kind::Actions, {}));
        status->click();
        QVERIFY(window.showingActions());
        QTreeWidget* runs = window.runList()->list();
        QTRY_COMPARE(runs->topLevelItemCount(), 1);
        QVERIFY(runs->topLevelItem(0)->text(1).startsWith(QLatin1String("CI #41")));
        QVERIFY(runs->topLevelItem(0)->font(1).bold());  // the one followed
        // (The side bar is built again when the repository changes: the item is looked for each time.)
        QTRY_COMPARE(window.sideBar()->itemFor(GitSideBar::Kind::Actions, {})->text(1), QStringLiteral("1"));
        RunView* run = window.runView();
        QCOMPARE(run->runId(), 5);
        QTreeWidget* jobs = run->jobList();
        QTRY_COMPARE(jobs->topLevelItemCount(), 2);
        QCOMPARE(jobs->topLevelItem(0)->text(1), QStringLiteral("Linux"));
        QCOMPARE(jobs->topLevelItem(0)->text(0), QStringLiteral("✓"));
        QCOMPARE(jobs->topLevelItem(0)->text(2), QStringLiteral("12 min 5 s"));
        QVERIFY(!jobs->topLevelItem(0)->isExpanded());
        QCOMPARE(jobs->topLevelItem(1)->text(0), QStringLiteral("●"));
        QVERIFY(jobs->topLevelItem(1)->isExpanded());  // running: open
        QCOMPARE(jobs->topLevelItem(1)->childCount(), 2);
        QCOMPARE(jobs->topLevelItem(1)->child(1)->text(1), QStringLiteral("2. Build"));
        QVERIFY(run->stateLabel()->text().contains(QLatin1String("Running")));
        shot(&window, QStringLiteral("github-actions"));
        // DP-02: the run deploys to production: followed until the deployment is done too, and
        // shown under the run's jobs.
        QString deployState = QStringLiteral("in_progress");
        gh.on("GET /repos/o/r/deployments", QJsonArray{deploymentJson(90, QStringLiteral("production"))});
        gh.on("GET /repos/o/r/deployments/90/statuses", [&deployState](const FakeGitHub::Request&) {
            const QJsonArray statuses{deploymentStatusJson(deployState, QStringLiteral("https://example.com"))};
            return FakeGitHub::Answer{200, QJsonDocument(statuses).toJson(QJsonDocument::Compact), {}};
        });
        QTRY_VERIFY2(status->text().contains(QStringLiteral("production ●")), qPrintable(status->text()));
        run->reload();
        QTRY_COMPARE(run->deploymentList()->topLevelItemCount(), 1);
        QVERIFY(run->deploymentList()->isVisible());
        QCOMPARE(run->deploymentList()->topLevelItem(0)->text(1), QStringLiteral("production"));
        QCOMPARE(run->deploymentList()->topLevelItem(0)->text(2), QStringLiteral("https://example.com"));
        state = QStringLiteral("completed");
        QTRY_VERIFY(!window.runFollower()->runs().isEmpty() && !window.runFollower()->runs().first().active());
        QVERIFY(window.runFollower()->following());  // the deployment is not done
        QVERIFY(status->text().contains(QLatin1String("running")));
        // DP-03: done while another window is in front: the system says so.
        QStringList notices;
        notice::setHandlerForTesting([&notices](const QString& title, const QString& body) { notices << title + u'|' + body; });
        QWidget other;
        other.resize(200, 100);
        other.show();
        other.activateWindow();
        QTRY_VERIFY(!window.isActiveWindow());
        deployState = QStringLiteral("success");
        QTRY_VERIFY(status->text().contains(QLatin1String("passed")));
        QVERIFY(status->text().contains(QStringLiteral("production ✓")));
        QVERIFY(!window.runFollower()->following());
        QCOMPARE(window.runFollower()->overall(), QStringLiteral("success"));
        QTRY_COMPARE(notices.size(), 1);
        QVERIFY(notices[0].contains(QLatin1String("GitHub Actions")));
        QVERIFY(notices[0].contains(QLatin1String("passed")));
        notice::setHandlerForTesting({});
        // "This Branch": the runs of the branch checked out.
        // (Among them: the follower asks the same path for the commit's runs.)
        const qsizetype before = gh.requestsTo("GET /repos/o/r/actions/runs").size();
        window.runList()->scopeBox()->setCurrentIndex(1);
        QTRY_VERIFY([&] {
            const auto asked = gh.requestsTo("GET /repos/o/r/actions/runs");
            return std::any_of(asked.cbegin() + before, asked.cend(),
                               [](const auto& r) { return r.query.contains(QLatin1String("branch=main")); });
        }());

        // DP-04: a run that failed: the failed job's log shows by itself, its error in sight;
        // its failed jobs run again, and the status bar follows them.
        gh.on("GET /repos/o/r/actions/runs/5", runJson(5, QStringLiteral("CI"), QStringLiteral("completed"), QStringLiteral("failure")));
        QJsonObject failedJobs = jobsJson(5);
        QJsonArray jobArray = failedJobs.value(u"jobs").toArray();
        QJsonObject sanitizers = jobArray[1].toObject();
        sanitizers.insert(QStringLiteral("status"), QStringLiteral("completed"));
        sanitizers.insert(QStringLiteral("conclusion"), QStringLiteral("failure"));
        sanitizers.insert(QStringLiteral("completed_at"), QStringLiteral("2026-12-09T10:05:00Z"));
        jobArray[1] = sanitizers;
        failedJobs.insert(QStringLiteral("jobs"), jobArray);
        gh.on("GET /repos/o/r/actions/runs/5/jobs", failedJobs);
        QByteArray log;
        for (int i = 0; i < 200; ++i) log += "2026-12-09T10:01:00.0000000Z line " + QByteArray::number(i) + "\n";
        log += "2026-12-09T10:04:59.0000000Z ##[error]Process completed with exit code 1.\n";
        gh.on("GET /repos/o/r/actions/jobs/52/logs", [&gh](const FakeGitHub::Request&) {
            return FakeGitHub::Answer{302, {}, {{"Location", (gh.url() + QStringLiteral("/storage/52.txt")).toUtf8()}}};
        });
        gh.on("GET /storage/52.txt", [log](const FakeGitHub::Request&) { return FakeGitHub::Answer{200, log, {}}; });
        run->reload();
        QTRY_VERIFY(run->rerunButton()->isVisible());
        QVERIFY(!run->cancelButton()->isVisible());
        QTRY_COMPARE(run->logJobId(), 52);
        QPlainTextEdit* logView = run->logView();
        QTRY_VERIFY(logView->toPlainText().endsWith(QLatin1String("Error: Process completed with exit code 1.")));
        QVERIFY(logView->isVisible());
        QCOMPARE(logView->textCursor().blockNumber(), 200);
        QCOMPARE(logView->extraSelections().size(), 1);
        QCOMPARE(jobs->currentItem()->text(1), QStringLiteral("Sanitizers"));
        // Another job: its log instead.
        gh.on("GET /repos/o/r/actions/jobs/51/logs", QJsonObject{{QStringLiteral("message"), QStringLiteral("Not Found")}}, 404);
        jobs->setCurrentItem(jobs->topLevelItem(0)->child(1));
        QCOMPARE(run->logJobId(), 51);
        QTRY_VERIFY(logView->toPlainText().startsWith(QLatin1String("Could not read the log")));
        // A refresh keeps the job chosen.
        run->reload();
        QTRY_VERIFY(!run->loading());
        QCOMPARE(run->logJobId(), 51);
        QCOMPARE(jobs->currentItem()->text(1), QStringLiteral("2. Build"));
        gh.on("POST /repos/o/r/actions/runs/5/rerun-failed-jobs", QJsonObject{}, 201);
        state = QStringLiteral("in_progress");
        gh.on("GET /repos/o/r/actions/runs/5", runJson(5, QStringLiteral("CI"), QStringLiteral("queued"), {}));
        QVERIFY(run->rerunFailedAction()->isEnabled());
        run->rerunFailedAction()->trigger();
        QTRY_COMPARE(gh.requestsTo("POST /repos/o/r/actions/runs/5/rerun-failed-jobs").size(), 1);
        QTRY_VERIFY(window.runFollower()->following());
        QCOMPARE(window.runFollower()->sha(), QStringLiteral("m3rg3"));
        QTRY_VERIFY(run->cancelButton()->isVisible());
        QVERIFY(!run->rerunButton()->isVisible());
        // Cancelled while it runs.
        gh.on("POST /repos/o/r/actions/runs/5/cancel", QJsonObject{}, 202);
        run->cancelButton()->click();
        QVERIFY(!run->cancelButton()->isEnabled());
        run->showRun(0);  // another one chosen before GitHub answers: the button is usable again
        QTRY_COMPARE(gh.requestsTo("POST /repos/o/r/actions/runs/5/cancel").size(), 1);
        QTRY_VERIFY(run->cancelButton()->isEnabled());
        run->showRun(5);
        QTRY_VERIFY(!run->loading());

        // AW-02: the second attempt passed: all the jobs again, with debug logging; failed
        // jobs cannot (none failed).
        QJsonObject second = runJson(5, QStringLiteral("CI"), QStringLiteral("completed"), QStringLiteral("success"));
        second.insert(QStringLiteral("run_attempt"), 2);
        gh.on("GET /repos/o/r/actions/runs/5", second);
        QJsonObject passedJobs = jobsJson(5);
        QJsonArray passedArray = passedJobs.value(u"jobs").toArray();
        QJsonObject passedSanitizers = passedArray[1].toObject();
        passedSanitizers.insert(QStringLiteral("id"), 62);
        passedSanitizers.insert(QStringLiteral("status"), QStringLiteral("completed"));
        passedSanitizers.insert(QStringLiteral("conclusion"), QStringLiteral("success"));
        passedSanitizers.insert(QStringLiteral("completed_at"), QStringLiteral("2026-12-09T10:20:00Z"));
        passedArray[1] = passedSanitizers;
        passedJobs.insert(QStringLiteral("jobs"), passedArray);
        gh.on("GET /repos/o/r/actions/runs/5/jobs", passedJobs);
        gh.on("GET /repos/o/r/actions/jobs/62/logs", QJsonObject{{QStringLiteral("message"), QStringLiteral("Not Found")}}, 404);
        run->reload();
        QTRY_VERIFY(run->rerunButton()->isVisible());
        QVERIFY(!run->rerunFailedAction()->isEnabled());
        QVERIFY(run->rerunAllAction()->isEnabled());
        // AW-04: both attempts; the first one shows its own (failed) jobs, and runs nothing again.
        QTRY_VERIFY(run->attemptBox()->isVisible());
        QTRY_VERIFY(!run->loading());
        shot(&window, QStringLiteral("github-actions-rerun"));
        QCOMPARE(run->attemptBox()->count(), 2);
        QCOMPARE(run->attemptBox()->itemText(0), QStringLiteral("Attempt 2 (latest)"));
        gh.on("GET /repos/o/r/actions/runs/5/attempts/1", runJson(5, QStringLiteral("CI"), QStringLiteral("completed"), QStringLiteral("failure")));
        gh.on("GET /repos/o/r/actions/runs/5/attempts/1/jobs", failedJobs);
        run->showAttempt(1);
        QTRY_VERIFY(!run->loading() && jobs->topLevelItemCount() == 2 && jobs->topLevelItem(1)->text(0) == QStringLiteral("✗"));
        QCOMPARE(run->shownAttempt(), 1);
        QVERIFY(!run->rerunButton()->isVisible());
        QCOMPARE(run->attemptBox()->currentData().toInt(), 1);
        QTRY_COMPARE(run->logJobId(), 52);  // its failed job's log
        {
            QMenu* menu = run->jobMenu(jobs->topLevelItem(1));
            QVERIFY(!menu->findChild<QAction*>(QStringLiteral("rerunJobAction"))->isEnabled());
            delete menu;
        }
        run->showAttempt(2);  // the latest
        QTRY_VERIFY(!run->loading() && jobs->topLevelItemCount() == 2 && jobs->topLevelItem(1)->text(0) == QStringLiteral("✓"));
        QCOMPARE(run->shownAttempt(), 0);
        QVERIFY(run->rerunButton()->isVisible());
        gh.on("POST /repos/o/r/actions/runs/5/rerun", QJsonObject{}, 201);
        run->debugLoggingAction()->setChecked(true);
        run->rerunAllAction()->trigger();
        QTRY_COMPARE(gh.requestsTo("POST /repos/o/r/actions/runs/5/rerun").size(), 1);
        QVERIFY(gh.requestsTo("POST /repos/o/r/actions/runs/5/rerun").first().json().value(u"enable_debug_logging").toBool());
        // AW-03: one job again, from its menu.
        gh.on("GET /repos/o/r/actions/runs/5", second);
        run->reload();
        QTRY_VERIFY(!run->loading() && run->rerunButton()->isVisible());
        gh.on("POST /repos/o/r/actions/jobs/62/rerun", QJsonObject{}, 201);
        run->debugLoggingAction()->setChecked(false);
        {
            QMenu* menu = run->jobMenu(jobs->topLevelItem(1)->child(0));
            QAction* again = menu->findChild<QAction*>(QStringLiteral("rerunJobAction"));
            QVERIFY(again->isEnabled());
            again->trigger();
            delete menu;
        }
        QTRY_COMPARE(gh.requestsTo("POST /repos/o/r/actions/jobs/62/rerun").size(), 1);

        // The follower asks every 50 ms here; while nothing changes the list is not asked again.
        QVERIFY(window.runFollower()->following());
        const auto listRequests = [&gh] {
            int n = 0;
            for (const auto& r : gh.requestsTo("GET /repos/o/r/actions/runs"))
                if (!r.query.contains(QLatin1String("head_sha="))) ++n;
            return n;
        };
        QTest::qWait(200);
        const int listed = listRequests();
        QTest::qWait(500);
        QVERIFY2(listRequests() - listed <= 1, qPrintable(QString::number(listRequests() - listed)));

        // AW-01: the workflows, and the runs of one.
        QComboBox* workflowBox = window.runList()->workflowBox();
        QTRY_COMPARE(workflowBox->count(), 3);
        QCOMPARE(workflowBox->itemText(1), QStringLiteral("CI"));
        QCOMPARE(workflowBox->itemText(2), QStringLiteral("Nightly (disabled)"));
        gh.on("GET /repos/o/r/actions/workflows/7/runs", runsJson({runJson(5, QStringLiteral("CI"), QStringLiteral("completed"), QStringLiteral("success"))}));
        window.runList()->chooseWorkflow(7);
        QTRY_COMPARE(gh.requestsTo("GET /repos/o/r/actions/workflows/7/runs").size(), 1);
        QVERIFY(gh.requestsTo("GET /repos/o/r/actions/workflows/7/runs").first().query.contains(QLatin1String("branch=main")));

        // AW-05: CI run by hand on develop, with its inputs; then followed.
        QPushButton* start = window.runList()->runWorkflowButton();
        QVERIFY(start->isEnabled());
        window.runList()->chooseWorkflow(8);  // disabled
        QVERIFY(!start->isEnabled());
        window.runList()->chooseWorkflow(7);
        QVERIFY(start->isEnabled());
        const QByteArray ciFile =
            "on:\n  push:\n  workflow_dispatch:\n    inputs:\n      version:\n        required: true\n"
            "      channel:\n        type: choice\n        options: [stable, beta]\n      dry_run:\n        type: boolean\n";
        gh.on("GET /repos/o/r/contents/.github/workflows/ci.yml", [ciFile](const FakeGitHub::Request& r) {
            // On main the file cannot be run by hand.
            const QByteArray text = r.query.contains(QLatin1String("ref=main")) ? QByteArray("on: push\n") : ciFile;
            return FakeGitHub::Answer{200, QJsonDocument(QJsonObject{{QStringLiteral("content"), QString::fromLatin1(text.toBase64())}}).toJson(), {}};
        });
        gh.on("GET /repos/o/r/branches", QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("main")}},
                                                    QJsonObject{{QStringLiteral("name"), QStringLiteral("develop")}}});
        gh.on("GET /repos/o/r/branches/develop", QJsonObject{{QStringLiteral("commit"), QJsonObject{{QStringLiteral("sha"), QStringLiteral("d3v")}}}});
        gh.on("POST /repos/o/r/actions/workflows/7/dispatches", QJsonObject{}, 204);
        bool asked = false;
        whenShown<RunWorkflowDialog>(QStringLiteral("runWorkflow"), [&asked](RunWorkflowDialog* d) {
            asked = true;
            QCOMPARE(d->branch(), QStringLiteral("main"));  // the branch checked out
            QTRY_VERIFY(!d->loading());
            QVERIFY(!d->runButton()->isEnabled());
            QVERIFY(d->messageLabel()->text().contains(QLatin1String("workflow_dispatch")));
            QTRY_COMPARE(d->branchBox()->count(), 2);
            d->branchBox()->setCurrentText(QStringLiteral("develop"));
            QTRY_VERIFY(!d->loading() && d->inputs().size() == 3);
            QVERIFY(!d->runButton()->isEnabled());  // version is required
            qobject_cast<QLineEdit*>(d->inputWidget(QStringLiteral("version")))->setText(QStringLiteral("3.9.0"));
            QVERIFY(d->runButton()->isEnabled());
            qobject_cast<QComboBox*>(d->inputWidget(QStringLiteral("channel")))->setCurrentIndex(1);
            qobject_cast<QCheckBox*>(d->inputWidget(QStringLiteral("dry_run")))->setChecked(true);
            // The file read again (the branch typed anew) keeps what was typed.
            d->branchBox()->setCurrentText(QStringLiteral("develop "));
            QVERIFY(!d->runButton()->isEnabled());
            QTRY_VERIFY(!d->loading() && d->runButton()->isEnabled());
            QCOMPARE(qobject_cast<QLineEdit*>(d->inputWidget(QStringLiteral("version")))->text(), QStringLiteral("3.9.0"));
            QCOMPARE(qobject_cast<QComboBox*>(d->inputWidget(QStringLiteral("channel")))->currentText(), QStringLiteral("beta"));
            QVERIFY(qobject_cast<QCheckBox*>(d->inputWidget(QStringLiteral("dry_run")))->isChecked());
            shot(d, QStringLiteral("github-run-workflow"));
            d->runButton()->click();
            // Typing while GitHub answers does not let it be run twice.
            qobject_cast<QLineEdit*>(d->inputWidget(QStringLiteral("version")))->setText(QStringLiteral("3.9.1"));
            QVERIFY(!d->runButton()->isEnabled());
        });
        start->click();
        QVERIFY(asked);
        QCOMPARE(gh.requestsTo("POST /repos/o/r/actions/workflows/7/dispatches").size(), 1);
        const QJsonObject order = gh.requestsTo("POST /repos/o/r/actions/workflows/7/dispatches").first().json();
        QCOMPARE(order.value(u"ref").toString(), QStringLiteral("develop"));
        const QJsonObject values = order.value(u"inputs").toObject();
        QCOMPARE(values.value(u"version").toString(), QStringLiteral("3.9.0"));  // as it was when sent
        QCOMPARE(values.value(u"channel").toString(), QStringLiteral("beta"));
        QCOMPARE(values.value(u"dry_run").toString(), QStringLiteral("true"));
        QTRY_COMPARE(window.runFollower()->sha(), QStringLiteral("d3v"));
        QCOMPARE(window.runFollower()->branch(), QStringLiteral("develop"));
    }

    // QA-02: a run that never finishes (a job queued on a runner that is off, an environment
    // waiting for approval) is asked about less often, and in the end no longer followed.
    void followerGivesUp() {
        FakeGitHub gh;
        Client::setApiBaseForTesting(gh.url());
        gh.on("GET /user", user(QStringLiteral("me")));
        gh.on("GET /repos/o/r/actions/runs", runsJson({runJson(5, QStringLiteral("CI"), QStringLiteral("queued"), {})}));
        gh.on("GET /repos/o/r/deployments", QJsonArray{});
        Session session(Repo{QStringLiteral("github.com"), QStringLiteral("o"), QStringLiteral("r")});
        Error error{1, QStringLiteral("not yet")};
        session.useToken(QStringLiteral("ghp_x"), false, [&](const Error& e, bool) { error = e; });
        QTRY_VERIFY(error.ok());
        RunFollower::setIntervalsForTesting(20, 10000, 150, 600);
        RunFollower follower;
        follower.setSession(&session);
        bool finished = false;
        connect(&follower, &RunFollower::finished, this, [&finished] { finished = true; });
        follower.follow(QStringLiteral("m3rg3"), QStringLiteral("develop"));
        QTRY_VERIFY(!follower.runs().isEmpty());
        QVERIFY(follower.following());
        QTRY_VERIFY_WITH_TIMEOUT(finished, 5000);
        RunFollower::setIntervalsForTesting(50, 10000, 15 * 60 * 1000, 3 * 60 * 60 * 1000);
        QVERIFY(follower.gaveUp());
        QVERIFY(!follower.following());
        QVERIFY2(follower.summary().contains(QLatin1String("no longer followed")), qPrintable(follower.summary()));
        // Slower after a while: far fewer questions than one every 20 ms for 600 ms.
        QVERIFY2(gh.requestsTo("GET /repos/o/r/actions/runs").size() < 20, qPrintable(QString::number(gh.requestsTo("GET /repos/o/r/actions/runs").size())));
    }

    // GH-06: a pull request of a branch not on GitHub yet: pushed, then opened.
    void opensOne() {
        FakeGitHub gh;
        Client::setApiBaseForTesting(gh.url());
        gh.on("GET /user", user(QStringLiteral("me")));
        gh.on("GET /repos/o/r/pulls", QJsonArray{});
        gh.on("GET /repos/o/r", QJsonObject{{QStringLiteral("default_branch"), QStringLiteral("main")}});
        gh.on("GET /repos/o/r/branches", QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("main")}},
                                                    QJsonObject{{QStringLiteral("name"), QStringLiteral("feature/x")}}});
        gh.on("POST /repos/o/r/pulls", pullJson(12, QStringLiteral("Add the dark mode"), QStringLiteral("feature/dark-mode")), 201);
        gh.on("GET /repos/o/r/pulls/12", pullJson(12, QStringLiteral("Add the dark mode"), QStringLiteral("feature/dark-mode")));
        GitTestRepo t;
        const QString bare = makeProject(t);
        t.git({"checkout", "-q", "-b", "feature/dark-mode"});
        t.commit(QStringLiteral("src/a.cpp"), "a\nb\nc\nd\ne\n", QStringLiteral("Add the dark mode"));
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        signIn(window);

        // The branch's menu in the side bar offers it.
        QMenu menu;
        window.sideBar()->fillMenu(&menu, window.sideBar()->itemFor(GitSideBar::Kind::Local, QStringLiteral("feature/dark-mode")));
        bool offered = false;
        for (QAction* a : menu.actions()) offered = offered || a->text().contains(QStringLiteral("Pull Re&quest"));
        QVERIFY(offered);

        bool shown = false;
        whenShown<NewPullRequestDialog>(QStringLiteral("newPullRequest"), [&](NewPullRequestDialog* d) {
            shown = true;
            QCOMPARE(d->baseBox()->currentText(), QStringLiteral("main"));
            QCOMPARE(d->titleField()->text(), QStringLiteral("Add the dark mode"));
            d->reviewersField()->setText(QStringLiteral("@bea, carl"));
            d->findChild<QPushButton*>(QStringLiteral("createPullRequest"))->click();
        });
        gh.on("POST /repos/o/r/pulls/12/requested_reviewers", QJsonObject{}, 201);
        window.newPullRequest();
        QTRY_VERIFY_WITH_TIMEOUT(shown, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(gh.requestsTo("POST /repos/o/r/pulls").size(), 1, 20000);
        const QJsonObject sent = gh.requestsTo("POST /repos/o/r/pulls").first().json();
        QCOMPARE(sent.value(u"head").toString(), QStringLiteral("feature/dark-mode"));
        QCOMPARE(sent.value(u"base").toString(), QStringLiteral("main"));
        QTRY_COMPARE(gh.requestsTo("POST /repos/o/r/pulls/12/requested_reviewers").size(), 1);
        const QJsonArray reviewers = gh.requestsTo("POST /repos/o/r/pulls/12/requested_reviewers").first().json().value(u"reviewers").toArray();
        QCOMPARE(reviewers.size(), 2);
        QCOMPARE(reviewers.first().toString(), QStringLiteral("bea"));
        // Pushed first, to the bare repository behind "origin".
        QVERIFY(!t.git({"branch", "--list", "feature/dark-mode"}, bare).trimmed().isEmpty());
        QTRY_COMPARE(window.pullRequestView()->number(), 12);
        QVERIFY(window.showingPullRequests());
    }

    // QA-03: the window open for hours. Its timers reload the list (every minute), the pull
    // request shown and Actions (every 10 s while a run goes on); here each reload is asked for
    // at once, 200 times, and GitHub answers something different each time (same
    // size). Nothing may pile up: the window ends with the objects it had, and memory stays.
    void openForHours() {
        FakeGitHub gh;
        Client::setApiBaseForTesting(gh.url());
        gh.on("GET /user", user(QStringLiteral("me")));
        serveDetail(gh);
        gh.on("GET /repos/o/r/actions/workflows", workflowsJson());
        int round = 0;
        auto json = [](const auto& value) {
            return FakeGitHub::Answer{200, QJsonDocument(value).toJson(QJsonDocument::Compact), {}};
        };
        gh.on("GET /repos/o/r/pulls", [&](const FakeGitHub::Request&) {
            return json(QJsonArray{pullJson(7, QStringLiteral("Dark mode %1").arg(round)),
                                   pullJson(8, QStringLiteral("Light mode %1").arg(round), QStringLiteral("feature/y"))});
        });
        gh.on("GET /repos/o/r/pulls/7", [&](const FakeGitHub::Request&) {
            return json(pullJson(7, QStringLiteral("Dark mode %1").arg(round)));
        });
        gh.on("GET /repos/o/r/issues/7/comments", [&](const FakeGitHub::Request&) {
            return json(QJsonArray{commentJson(1, QStringLiteral("carl"), QStringLiteral("2026-12-01T11:00:00Z"), QStringLiteral("Nice %1").arg(round)),
                                   commentJson(2, QStringLiteral("ana"), QStringLiteral("2026-12-01T12:00:00Z"), QStringLiteral("Round %1").arg(round))});
        });
        auto runState = [&] { return round % 2 ? QStringLiteral("in_progress") : QStringLiteral("queued"); };
        gh.on("GET /repos/o/r/actions/runs", [&](const FakeGitHub::Request&) {
            return json(runsJson({runJson(5, QStringLiteral("CI"), runState(), {}), runJson(6, QStringLiteral("Lint"), QStringLiteral("completed"), QStringLiteral("success"))}));
        });
        gh.on("GET /repos/o/r/actions/runs/5", [&](const FakeGitHub::Request&) { return json(runJson(5, QStringLiteral("CI"), runState(), {})); });
        gh.on("GET /repos/o/r/actions/runs/5/jobs", jobsJson(5));

        GitTestRepo t;
        makeProject(t);
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.resize(1300, 800);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        signIn(window);
        PullRequestList* list = window.pullRequestList();
        PullRequestView* view = window.pullRequestView();
        QTRY_COMPARE(list->list()->topLevelItemCount(), 2);
        view->showPull(7);
        QTRY_COMPARE(view->detail().pull.number, 7);
        window.showActions();
        RunList* runs = window.runList();
        RunView* run = window.runView();
        QTRY_COMPARE(runs->list()->topLevelItemCount(), 2);
        run->showRun(5);
        QTRY_COMPARE(run->runId(), 5);

        qsizetype requests = 0;
        auto cycle = [&](int times) {
            for (int i = 0; i < times; ++i) {
                ++round;
                window.showPullRequests();
                list->reload();
                view->reload();
                QTRY_VERIFY(!list->loading() && !view->loading());
                window.showActions();
                runs->reload();
                run->reload();
                QTRY_VERIFY(!runs->loading() && !run->loading());
            }
            requests += gh.requests().size();
            gh.clearRequests();  // the fake server's own record of them, not the window's
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QCoreApplication::processEvents();
        };
        auto objects = [&] { return window.findChildren<QObject*>().size(); };
        cycle(30);  // caches and fonts settle
        QVERIFY2(view->titleLabel()->text().contains(QStringLiteral("Dark mode %1").arg(round)), qPrintable(view->titleLabel()->text()));
        QVERIFY(view->conversation()->toPlainText().contains(QStringLiteral("Round %1").arg(round)));
        const qsizetype objectsBefore = objects();
        const qsizetype windowsBefore = QApplication::topLevelWidgets().size();
        const qint64 memoryBefore = heapInUse();
        const qsizetype requestsBefore = requests;
        cycle(200);
        const qint64 memoryAfter = heapInUse();
        qInfo("%lld requests; objects %lld -> %lld; heap %.1f -> %.1f MiB", qlonglong(requests - requestsBefore),
              qlonglong(objectsBefore), qlonglong(objects()), double(memoryBefore) / (1 << 20), double(memoryAfter) / (1 << 20));
        QVERIFY(view->conversation()->toPlainText().contains(QStringLiteral("Round %1").arg(round)));
        // A timer may come and go; anything kept per round would be hundreds more.
        QVERIFY2(objects() <= objectsBefore + 2, qPrintable(QString::number(objects())));
        QCOMPARE(QApplication::topLevelWidgets().size(), windowsBefore);
#if !defined(__SANITIZE_ADDRESS__) && !(defined(__has_feature) && __has_feature(address_sanitizer))
        // 200 rounds are over 3 hours of the list's timer; a reply or a conversation kept per
        // round would be well over this (the fake server's own record of requests was 20 MiB).
        if (memoryBefore > 0) QVERIFY2(memoryAfter - memoryBefore < 2 * 1024 * 1024, "the heap grows");
#endif
    }

    // GH-08: checking out a pull request's branch.
    void checksOneOut() {
        FakeGitHub gh;
        Client::setApiBaseForTesting(gh.url());
        gh.on("GET /user", user(QStringLiteral("me")));
        gh.on("GET /repos/o/r/pulls", QJsonArray{pullJson(7, QStringLiteral("Dark mode"))});
        serveDetail(gh);
        GitTestRepo t;
        makeProject(t);
        t.git({"branch", "-D", "feature/x"});
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        signIn(window);
        window.pullRequestView()->showPull(7);
        QTRY_COMPARE(window.pullRequestView()->detail().pull.number, 7);
        window.pullRequestView()->checkoutButton()->click();
        QTRY_COMPARE_WITH_TIMEOUT(repo->branch(), QStringLiteral("feature/x"), 20000);
    }
};

QTEST_MAIN(TestGitHubWindow)
#include "tst_githubwindow.moc"
