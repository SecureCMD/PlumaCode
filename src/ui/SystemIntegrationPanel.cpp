// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/SystemIntegrationPanel.h"

#include <QCoreApplication>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "app/FileAssociations.h"
#include "ui/Chrome.h"
#include "ui/FinderIntegrationView.h"

namespace {

QLabel* title(const QString& text, QWidget* parent) {
    auto* label = new QLabel(QStringLiteral("<b>%1</b>").arg(text.toHtmlEscaped()), parent);
    return label;
}

QLabel* paragraph(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    return label;
}

}  // namespace

SystemIntegrationPanel::SystemIntegrationPanel(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
#ifdef Q_OS_MACOS
    layout->addWidget(title(tr("Finder"), this));
    finder_ = new FinderIntegrationView(this);
    layout->addWidget(finder_);
    layout->addSpacing(12);
#endif
    layout->addWidget(title(tr("Open with PlumaCode"), this));
    layout->addWidget(paragraph(tr("Tick the kinds of files that PlumaCode should open when you double-click them. Untick one "
                                   "to give it back to the application it had."),
                                this));
#if defined(Q_OS_MACOS)
    layout->addWidget(paragraph(tr("Some extensions share a type in macOS (.yml and .yaml, .htm and .html): they change together."), this));
#elif defined(Q_OS_WIN)
    layout->addWidget(paragraph(tr("If you chose another application for one of them in Windows, Windows asks in its own window: "
                                   "choose PlumaCode there, with “Always”."),
                                this));
#else
    layout->addWidget(paragraph(tr("Extensions of the same kind of file (its MIME type) change together."), this));
#endif
    unavailable_ = paragraph(QString(), this);
    unavailable_->hide();
    layout->addWidget(unavailable_);

    types_ = new QTreeWidget(this);
    types_->setHeaderHidden(true);
    types_->setColumnCount(1);
    types_->setRootIsDecorated(true);
    types_->setStyleSheet(chrome::ticks());
    for (const fileassoc::Group& group : fileassoc::groups()) {
        auto* parentItem = new QTreeWidgetItem(types_, {QCoreApplication::translate("FileAssociations", group.name)});
        parentItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        parentItem->setCheckState(0, Qt::Unchecked);
        for (const QString& ext : group.extensions) {
            auto* child = new QTreeWidgetItem(parentItem, {u'.' + ext});
            child->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
            child->setCheckState(0, Qt::Unchecked);
            child->setData(0, Qt::UserRole, ext);
            items_.insert(ext, child);
        }
    }
    types_->expandAll();
    // Some fourteen rows at least: the list is what the panel is for.
    types_->setMinimumHeight(types_->fontMetrics().height() * 14);
    connect(types_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) { changed(item); });
    layout->addWidget(types_, 1);

    message_ = paragraph(QString(), this);
    message_->hide();
    layout->addWidget(message_);
    auto* again = new QPushButton(tr("Check Again"), this);
    again->setToolTip(tr("Reads again which application opens each kind of file (it may have been changed elsewhere)."));
    connect(again, &QPushButton::clicked, this, &SystemIntegrationPanel::refresh);
    layout->addWidget(again, 0, Qt::AlignLeft);
    refresh();
}

QTreeWidgetItem* SystemIntegrationPanel::item(const QString& extension) const {
    return items_.value(extension);
}

QString SystemIntegrationPanel::message() const {
    return message_->isHidden() ? QString() : message_->text();
}

void SystemIntegrationPanel::refresh() {
    if (finder_) finder_->refresh();
    fileassoc::System& system = fileassoc::system();
    const QString why = system.unavailable();
    unavailable_->setText(why);
    unavailable_->setVisible(!why.isEmpty());
    types_->setEnabled(why.isEmpty());
    const QHash<QString, bool> states = why.isEmpty() ? system.defaults(fileassoc::allExtensions()) : QHash<QString, bool>();
    updating_ = true;
    for (int i = 0; i < types_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* group = types_->topLevelItem(i);
        int on = 0;
        for (int k = 0; k < group->childCount(); ++k) {
            QTreeWidgetItem* child = group->child(k);
            const bool checked = states.value(child->data(0, Qt::UserRole).toString());
            child->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
            on += checked;
        }
        group->setCheckState(0, on == 0 ? Qt::Unchecked : on == group->childCount() ? Qt::Checked : Qt::PartiallyChecked);
    }
    updating_ = false;
}

void SystemIntegrationPanel::changed(QTreeWidgetItem* item) {
    if (updating_) return;
    const bool on = item->checkState(0) != Qt::Unchecked;
    QStringList extensions;
    if (item->parent()) {
        extensions << item->data(0, Qt::UserRole).toString();
    } else {
        // A group: all of it, those not as asked yet.
        for (int k = 0; k < item->childCount(); ++k) extensions << item->child(k)->data(0, Qt::UserRole).toString();
    }
    apply(extensions, on);
}

void SystemIntegrationPanel::apply(const QStringList& extensions, bool on) {
    fileassoc::System& system = fileassoc::system();
    const QHash<QString, bool> now = system.defaults(extensions);
    QStringList errors;
    for (const QString& ext : extensions) {
        if (now.value(ext) == on) continue;
        QString error;
        if (!system.setDefault(ext, on, &error)) errors << (error.isEmpty() ? tr(".%1: it could not be changed").arg(ext) : error);
    }
    message_->setText(errors.join(u'\n'));
    message_->setVisible(!errors.isEmpty());
    refresh();
}
