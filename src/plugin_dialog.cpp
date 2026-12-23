// Browser for the outside plugins installed on this computer.
#include "host.h"
#include "ui.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

PluginDialog::PluginDialog(bool instruments, QWidget* parent) : QDialog(parent), inst(instruments) {
    setWindowTitle(inst ? "Outside Instruments" : "Outside Effects");
    resize(620, 460);
    auto* v = new QVBoxLayout(this);
    search = new QLineEdit; search->setPlaceholderText("Search by name or maker"); search->setClearButtonEnabled(true);
    tree = new QTreeWidget; tree->setHeaderLabels({"Name", "Maker", "Format"}); tree->setRootIsDecorated(false); tree->setUniformRowHeights(true);
    tree->setColumnWidth(0, 300); tree->setColumnWidth(1, 180);
    status = new QLabel; status->setObjectName("dim"); status->setWordWrap(true);
    auto* row = new QHBoxLayout;
    auto* again = new QPushButton("Search Again"); again->setToolTip("Looks at every plugin again, also those that could not be read before");
    auto* cancel = new QPushButton("Cancel"); ok = new QPushButton(inst ? "Use Instrument" : "Add Effect"); ok->setDefault(true);
    row->addWidget(again); row->addStretch(); row->addWidget(cancel); row->addWidget(ok);
    v->addWidget(search); v->addWidget(tree, 1); v->addWidget(status); v->addLayout(row);
    connect(search, &QLineEdit::textChanged, this, &PluginDialog::fill);
    connect(again, &QPushButton::clicked, this, [] { PluginList::get().scan(true); });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(tree, &QTreeWidget::itemDoubleClicked, this, &QDialog::accept);
    connect(tree, &QTreeWidget::itemSelectionChanged, this, [this] { ok->setEnabled(tree->currentItem() != nullptr); });
    connect(&PluginList::get(), &PluginList::changed, this, &PluginDialog::fill);
    PluginList::get().scan();
    fill();
    search->setFocus();
}

void PluginDialog::fill() {
    PluginList& l = PluginList::get();
    QString keep = tree->currentItem() ? tree->currentItem()->data(0, Qt::UserRole + 1).toString() : QString(), want = search->text().trimmed();
    tree->clear();
    int count = 0;
    for (size_t i = 0; i < l.plugins.size(); i++) {
        const PluginInfo& p = l.plugins[i];
        if (p.instrument != inst) continue;
        count++;
        QString name = QString::fromStdString(p.name), vendor = QString::fromStdString(p.vendor);
        if (!want.isEmpty() && !name.contains(want, Qt::CaseInsensitive) && !vendor.contains(want, Qt::CaseInsensitive)) continue;
        auto* it = new QTreeWidgetItem(tree, {name, vendor, QString::fromStdString(p.format).toUpper()});
        it->setData(0, Qt::UserRole, (int)i);
        QString id = QString::fromStdString(p.format + ":" + p.path + ":" + p.id);
        it->setData(0, Qt::UserRole + 1, id);
        if (id == keep) tree->setCurrentItem(it);
    }
    if (!tree->currentItem() && tree->topLevelItemCount()) tree->setCurrentItem(tree->topLevelItem(0));
    ok->setEnabled(tree->currentItem() != nullptr);
    QString s = l.scanning() ? "Looking for plugins…" : count ? QString("%1 found").arg(count) : QString("None found. Install some with your package manager, for example surge-xt or lsp-plugins, or put them in ~/.clap, ~/.vst3 or ~/.lv2.");
    if (!l.broken.empty() && !l.scanning()) s += QString("   ·   %1 could not be used (hold the mouse here to see why)").arg(l.broken.size());
    QStringList why;
    for (auto& x : l.broken) why << (x.file.isEmpty() ? "LV2" : x.file.section('/', -1)) + ": " + x.why;
    status->setToolTip(why.mid(0, 30).join("\n"));
    status->setText(s);
}

PluginInfo PluginDialog::chosen() const {
    auto* it = tree->currentItem();
    size_t i = it ? (size_t)it->data(0, Qt::UserRole).toInt() : 0;
    return it && i < PluginList::get().plugins.size() ? PluginList::get().plugins[i] : PluginInfo();
}
