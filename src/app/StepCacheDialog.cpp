#include "app/StepCacheDialog.h"
#include "cad/StepCache.h"
#include "core/LocalPath.h"

#include <QCheckBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace rcv {
namespace {
constexpr auto Enabled = "step/cacheEnabled"; // Keep the user's existing opt-out.
constexpr auto Directory = "modelCache/directory";
constexpr auto Quota = "modelCache/quotaMiB";
constexpr auto CustomFolder = "EasyViewerCache";
constexpr qint64 MiB = 1LL << 20;
constexpr int MaxMiB = 256 * 1024; // At most 256 entries of 1 GiB each.

QString sizeLabel(qint64 bytes) {
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeIecFormat);
}

void savePreferences(QWidget* parent, QSettings& settings) {
    settings.sync();
    if (settings.status() != QSettings::NoError)
        QMessageBox::warning(parent, QObject::tr("缓存设置"),
                             QObject::tr("无法保存偏好设置，本次运行仍会应用你的选择。"));
}

bool isCustomDirectory(const QString& path) {
    return QFileInfo(path).fileName().compare(CustomFolder, Qt::CaseInsensitive) == 0;
}
}

std::shared_ptr<StepCache> StepCacheDialog::fromSettings() {
    QSettings settings;
    const int limit = settings.value(Quota).toInt();
    auto path = StepCache::defaultDirectory();
    if (settings.contains(Directory)) {
        // A missing external drive must never cause a write to the default location.
        path = settings.value(Directory).toString();
        if (!isLocalPath(path) || !QDir::isAbsolutePath(path) || !isCustomDirectory(QDir::cleanPath(path)))
            path.clear();
    }
    auto cache = std::make_shared<StepCache>(path, (limit > 0 && limit <= MaxMiB ? limit : 2048) * MiB);
    cache->setEnabled(settings.value(Enabled, true).toBool());
    return cache;
}

StepCacheDialog::StepCacheDialog(std::shared_ptr<StepCache> cache, QWidget* parent)
    : QDialog(parent), cache_(std::move(cache)) {
    setWindowTitle(tr("模型缓存管理"));
    setObjectName("stepCacheDialog");
    resize(780, 530);
    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(10);
    auto* enabled = new QCheckBox(tr("在本机缓存 STEP 和 X_T 模型，加快下次打开"), this);
    enabled->setObjectName("stepCacheEnabled");
    enabled->setChecked(cache_->enabled());
    connect(enabled, &QCheckBox::toggled, this, [this](bool on) {
        cache_->setEnabled(on);
        QSettings settings;
        settings.setValue(Enabled, on);
        savePreferences(this, settings);
    });
    layout->addWidget(enabled);
    auto* hint = new QLabel(tr("缓存含文件名、装配、几何和测量权限，未加密。关闭后停止读写磁盘缓存，已有条目仍可删除。"), this);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto* location = new QHBoxLayout;
    auto* locationLabel = new QLabel(tr("缓存目录"), this);
    location->addWidget(locationLabel);
    directory_ = new QLineEdit(this);
    directory_->setObjectName("modelCacheDirectory");
    directory_->setReadOnly(true);
    directory_->setPlaceholderText(tr("目录不可用，请更改或恢复默认目录"));
    locationLabel->setBuddy(directory_);
    location->addWidget(directory_, 1);
    auto* open = new QPushButton(tr("打开"), this);
    open->setObjectName("modelCacheOpen");
    auto* choose = new QPushButton(tr("更改…"), this);
    choose->setObjectName("modelCacheChoose");
    reset_ = new QPushButton(tr("恢复默认目录"), this);
    reset_->setObjectName("modelCacheDefault");
    location->addWidget(open);
    location->addWidget(choose);
    location->addWidget(reset_);
    layout->addLayout(location);
    connect(open, &QPushButton::clicked, this, &StepCacheDialog::openDirectory);
    connect(choose, &QPushButton::clicked, this, [this] {
        chooseDirectory(QFileDialog::getExistingDirectory(this, tr("选择本地缓存的上级目录"),
                                                         QFileInfo(cache_->directory()).absolutePath()));
    });
    connect(reset_, &QPushButton::clicked, this, [this] {
        configure(StepCache::defaultDirectory(), cache_->quotaBytes());
    });
    auto* locationHint = new QLabel(tr("自定义位置使用所选目录下的 EasyViewerCache 文件夹。切换后保留原缓存，不自动迁移。"), this);
    locationHint->setWordWrap(true);
    layout->addWidget(locationHint);
    auto* capacity = new QHBoxLayout;
    auto* capacityLabel = new QLabel(tr("容量上限"), this);
    capacity->addWidget(capacityLabel);
    quota_ = new QSpinBox(this);
    quota_->setObjectName("modelCacheQuota");
    quota_->setRange(1, MaxMiB);
    quota_->setSuffix(" MiB");
    quota_->setSingleStep(256);
    quota_->setValue(int(cache_->quotaBytes() / MiB));
    capacityLabel->setBuddy(quota_);
    capacity->addWidget(quota_);
    apply_ = new QPushButton(tr("应用容量"), this);
    apply_->setObjectName("modelCacheApply");
    apply_->setDefault(true);
    apply_->setEnabled(false);
    capacity->addWidget(apply_);
    capacity->addWidget(new QLabel(tr("默认 2,048 MiB（2 GiB），最多 256 GiB"), this));
    capacity->addStretch();
    layout->addLayout(capacity);
    connect(quota_, &QSpinBox::valueChanged, this, [this](int value) {
        apply_->setEnabled(value * MiB != cache_->quotaBytes());
    });
    connect(apply_, &QPushButton::clicked, this, [this] {
        configure(cache_->directory(), quota_->value() * MiB);
    });
    summary_ = new QLabel(this);
    summary_->setObjectName("stepCacheSummary");
    auto bold = summary_->font();
    bold.setBold(true);
    summary_->setFont(bold);
    layout->addWidget(summary_);
    usage_ = new QProgressBar(this);
    usage_->setTextVisible(false);
    usage_->setRange(0, 1000);
    usage_->setFixedHeight(8);
    layout->addWidget(usage_);
    list_ = new QTreeWidget(this);
    list_->setObjectName("stepCacheList");
    list_->setHeaderLabels({tr("模型文件"), tr("格式"), tr("源单位"), tr("占用空间"), tr("缓存时间")});
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i : {1,2,3,4}) list_->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
    list_->setRootIsDecorated(false);
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setAlternatingRowColors(true);
    list_->setTextElideMode(Qt::ElideMiddle);
    layout->addWidget(list_, 1);
    empty_ = new QLabel(this);
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setWordWrap(true);
    layout->addWidget(empty_, 1);
    auto* limits = new QLabel(tr("源文件上限为 STEP 1 GiB、X_T 500 MiB。单项缓存最多 800 万个三角形、1 GiB。总容量超限时优先移除较早的缓存。"), this);
    limits->setWordWrap(true);
    layout->addWidget(limits);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    buttons->button(QDialogButtonBox::Close)->setText(tr("关闭"));
    auto* reload = buttons->addButton(tr("刷新"), QDialogButtonBox::ActionRole);
    remove_ = buttons->addButton(tr("删除所选"), QDialogButtonBox::ActionRole);
    remove_->setObjectName("stepCacheRemove");
    clear_ = buttons->addButton(tr("清空缓存…"), QDialogButtonBox::ActionRole);
    clear_->setObjectName("stepCacheClear");
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(reload, &QPushButton::clicked, this, &StepCacheDialog::refresh);
    connect(list_, &QTreeWidget::itemSelectionChanged, this, [this]{
        remove_->setEnabled(!list_->selectedItems().isEmpty());
    });
    connect(remove_, &QPushButton::clicked, this, [this]{ erase(false); });
    connect(clear_, &QPushButton::clicked, this, [this]{ erase(true); });
    layout->addWidget(buttons);
    refresh();
}

void StepCacheDialog::chooseDirectory(const QString& parent) {
    if (parent.isEmpty()) return;
    if (!isLocalPath(parent) || !QDir::isAbsolutePath(parent) || !QFileInfo(parent).isDir()) {
        QMessageBox::warning(this, tr("缓存目录"), tr("请选择可用的本地文件夹。"));
        return;
    }
    const auto folder = QDir::cleanPath(parent);
    const auto standard = StepCache::defaultDirectory();
    const auto path = QFileInfo(folder) == QFileInfo(standard) ? standard
                      : isCustomDirectory(folder) ? folder : QDir(folder).filePath(CustomFolder);
    configure(path, cache_->quotaBytes());
}

void StepCacheDialog::configure(const QString& path, qint64 quota) {
    const auto entries = StepCache(path, quota).entries();
    qint64 bytes = 0;
    for (const auto& entry : entries) bytes += entry.bytes;
    if (bytes > quota || entries.size() > StepCache::MaxEntries) {
        QMessageBox confirm(QMessageBox::Question, tr("模型缓存管理"),
                            tr("应用设置并移除超出上限的缓存？"), QMessageBox::Cancel, this);
        confirm.setOption(QMessageBox::Option::DontUseNativeDialog);
        confirm.setInformativeText(tr("目标目录中已有 %1 项缓存，共 %2。应用后将从较早的条目开始移除，直到符合上限。原模型文件不受影响。")
                                   .arg(entries.size()).arg(sizeLabel(bytes)));
        auto* ok = confirm.addButton(tr("应用并移除"), QMessageBox::DestructiveRole);
        confirm.setDefaultButton(QMessageBox::Cancel);
        confirm.exec();
        if (confirm.clickedButton() != ok) return;
    }
    QString error;
    if (!cache_->configure(path, quota, &error)) {
        QMessageBox::warning(this, tr("缓存设置未生效"), error);
        refresh();
        return;
    }
    QSettings settings;
    if (cache_->directory() == StepCache::defaultDirectory()) settings.remove(Directory);
    else settings.setValue(Directory, cache_->directory());
    settings.setValue(Quota, int(cache_->quotaBytes() / MiB));
    savePreferences(this, settings);
    refresh();
}

void StepCacheDialog::openDirectory() {
    QString error;
    if (!cache_->ensureDirectory(&error)) {
        QMessageBox::warning(this, tr("无法打开缓存目录"), error);
        return;
    }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(cache_->directory())))
        QMessageBox::warning(this, tr("无法打开缓存目录"), tr("系统无法打开该文件夹，请复制目录路径后手动打开。"));
}

void StepCacheDialog::refresh() {
    const auto path = cache_->directory();
    if (directory_->text() != QDir::toNativeSeparators(path)) {
        directory_->setText(QDir::toNativeSeparators(path));
        directory_->setCursorPosition(0);
    }
    directory_->setToolTip(QStringLiteral("<qt>%1</qt>").arg(directory_->text().toHtmlEscaped()));
    reset_->setEnabled(path != StepCache::defaultDirectory());
    apply_->setEnabled(quota_->value() * MiB != cache_->quotaBytes());
    const QFileInfo folder(path);
    const bool unavailable = path.isEmpty() || folder.isSymbolicLink()
        || (folder.exists() && (!folder.isDir() || !folder.isWritable()))
        || (isCustomDirectory(path) && !folder.dir().exists());
    empty_->setText(unavailable ? tr("缓存目录不可用，请检查磁盘连接及权限，或更改目录。")
                                : tr("暂无缓存。打开符合条件的 STEP 或 X_T 文件后，会在这里显示。"));
    const auto entries = cache_->entries();
    qint64 bytes = 0;
    list_->clear();
    for (const auto& entry : entries) {
        auto* row = new QTreeWidgetItem(list_, {entry.fileName.isEmpty() ? tr("无法识别的缓存") : entry.fileName,
                entry.format, entry.sourceUnit.isEmpty() ? QStringLiteral("—") : entry.sourceUnit,
                sizeLabel(entry.bytes), entry.modified.toLocalTime().toString("yyyy-MM-dd HH:mm:ss")});
        row->setToolTip(0, QStringLiteral("<qt>%1</qt>").arg(row->text(0).toHtmlEscaped()));
        row->setData(0, Qt::UserRole, entry.id);
        row->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        bytes += entry.bytes;
    }
    const auto quota = cache_->quotaBytes();
    usage_->setValue(quota > 0 ? int(std::min<double>(1000., bytes * 1000. / quota)) : 0);
    summary_->setText(tr("共 %1 项 / 最多 %2 项      已用 %3 / %4")
        .arg(entries.size()).arg(StepCache::MaxEntries).arg(sizeLabel(bytes), sizeLabel(quota)));
    list_->setVisible(!entries.isEmpty());
    empty_->setVisible(entries.isEmpty());
    remove_->setEnabled(false);
    clear_->setEnabled(!entries.isEmpty());
}

void StepCacheDialog::erase(bool all) {
    QStringList ids;
    for (const auto* item : list_->selectedItems()) ids << item->data(0, Qt::UserRole).toString();
    if (!all && ids.isEmpty()) return;
    QMessageBox confirm(QMessageBox::Question, tr("模型缓存管理"),
        all ? tr("清空当前目录中的全部模型缓存？") : tr("删除所选的 %1 项缓存？").arg(ids.size()),
        QMessageBox::Cancel, this);
    confirm.setOption(QMessageBox::Option::DontUseNativeDialog);
    confirm.setInformativeText(tr("原文件和已打开的窗口不受影响。下次打开时可能需要重新转换。"));
    auto* ok = confirm.addButton(all ? tr("清空") : tr("删除"), QMessageBox::DestructiveRole);
    confirm.setDefaultButton(QMessageBox::Cancel);
    confirm.exec();
    if (confirm.clickedButton() != ok) return;
    bool success = true;
    if (all) success = cache_->clear();
    else for (const auto& id : ids) success &= cache_->remove(id);
    refresh();
    if (!success)
        QMessageBox::warning(this, tr("缓存删除未完成"), tr("部分缓存正在使用或无法删除。请刷新后重试。"));
}
}
