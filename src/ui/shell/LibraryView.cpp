#include "ui/shell/LibraryView.h"

#include "core/AppState.h"
#include "platform/WindowUtils.h"
#include "services/LibraryIndex.h"
#include "ui/theme/IconProvider.h"

#include <QAbstractListModel>
#include <QCollator>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFocusEvent>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QMetaObject>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadialGradient>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>
#include <algorithm>
#include <functional>

namespace obscam::ui {
namespace {

enum LibraryRole {
    FilePathRole = Qt::UserRole + 1,
    FileNameRole,
    FileSizeRole,
    ModifiedMsRole,
    ExtensionRole,
    KindRole,
    ThumbnailRole,
    ProbedRole,
    ValidRole,
};

QColor audioAccentFor(const QString &ext)
{
    if (ext.compare(QLatin1String("mp3"), Qt::CaseInsensitive) == 0) {
        return QColor(0x38, 0xbd, 0xf8);
    }
    return QColor(0xfa, 0xcc, 0x15);
}

QString audioBadgeLabel(const QString &ext)
{
    const QString up = ext.toUpper();
    return up.isEmpty() ? QStringLiteral("AUD") : up.left(4);
}

void drawScaledCrop(QPainter &p, const QRect &target, const QImage &img)
{
    if (img.isNull() || target.isEmpty()) {
        return;
    }
    const QSizeF imgSz = img.size();
    const QSizeF dstSz = target.size();
    const qreal scale = qMax(dstSz.width() / imgSz.width(), dstSz.height() / imgSz.height());
    const qreal srcW = dstSz.width() / scale;
    const qreal srcH = dstSz.height() / scale;
    const QRectF srcRect((imgSz.width() - srcW) * 0.5, (imgSz.height() - srcH) * 0.5, srcW, srcH);
    p.drawImage(QRectF(target), img, srcRect);
}

void drawScaledFit(QPainter &p, const QRect &target, const QImage &img)
{
    if (img.isNull() || target.isEmpty()) {
        return;
    }
    const QSize fitted = img.size().scaled(target.size(), Qt::KeepAspectRatio);
    const QRect dst(target.x() + (target.width() - fitted.width()) / 2,
                    target.y() + (target.height() - fitted.height()) / 2,
                    fitted.width(),
                    fitted.height());
    p.drawImage(dst, img);
}

void drawGenericPlaceholder(QPainter &p, const QRect &rect, MediaKind kind, int iconPx, qreal dpr)
{
    QString iconName = QStringLiteral("film-placeholder");
    QColor glow(45, 146, 254, 70);
    QColor tint(148, 178, 214);
    if (kind == MediaKind::Audio) {
        iconName = QStringLiteral("waveform-placeholder");
        glow = QColor(168, 85, 247, 75);
        tint = QColor(196, 176, 224);
    } else if (kind == MediaKind::Image) {
        iconName = QStringLiteral("settings-image");
        glow = QColor(34, 197, 94, 65);
        tint = QColor(142, 186, 148);
    }
    const qreal radius = qMax(rect.width(), rect.height()) * 0.44;
    QRadialGradient grad(rect.center(), radius);
    grad.setColorAt(0.0, glow);
    grad.setColorAt(1.0, Qt::transparent);
    p.fillRect(rect, grad);

    const QPixmap pm = loadTintedSvg(iconName, {iconPx, iconPx}, tint, dpr);
    p.drawPixmap(rect.x() + (rect.width() - iconPx) / 2,
                 rect.y() + (rect.height() - iconPx) / 2,
                 pm);
}

void drawAudioCard(QPainter &p, const QRect &rect, const QString &ext, bool compact)
{
    p.fillRect(rect, QColor(0x02, 0x05, 0x0a));
    QRadialGradient grad(QPointF(rect.center().x(), rect.top() + rect.height() * 0.44),
                         qMax(rect.width(), rect.height()) * 0.55);
    grad.setColorAt(0.0, QColor(168, 85, 247, 90));
    grad.setColorAt(1.0, Qt::transparent);
    p.fillRect(rect, grad);

    QFont f = p.font();
    f.setFamily(QStringLiteral("Segoe UI"));
    f.setBold(true);
    f.setPixelSize(compact ? 14 : 20);
    p.setFont(f);
    p.setPen(audioAccentFor(ext));
    const QRect labelRect(rect.left(), rect.top(), rect.width(), static_cast<int>(rect.height() * 0.68));
    p.drawText(labelRect, Qt::AlignCenter, audioBadgeLabel(ext));

    // Subtle horizontal dotted level baseline matching Bandicam's audio card.
    const int dotCount = compact ? 7 : 13;
    const int dotSize = compact ? 2 : 3;
    const int gap = compact ? 6 : 8;
    const int totalW = (dotCount - 1) * gap + dotSize;
    const int startX = rect.center().x() - totalW / 2;
    const int dotY = rect.top() + static_cast<int>(rect.height() * 0.72);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0xe2, 0xe8, 0xf0, 210));
    for (int i = 0; i < dotCount; ++i) {
        p.drawEllipse(startX + i * gap, dotY, dotSize, dotSize);
    }
}

void drawSmallAudioBadge(QPainter &p, const QRect &rect, const QString &ext)
{
    p.fillRect(rect, QColor(0x10, 0x16, 0x22));
    p.setPen(QPen(QColor(0x2d, 0x5d, 0xa8), 1.0));
    p.drawRect(rect.adjusted(0, 0, -1, -1));

    QFont f = p.font();
    f.setFamily(QStringLiteral("Segoe UI"));
    f.setBold(true);
    f.setPixelSize(8);
    p.setFont(f);
    p.setPen(audioAccentFor(ext));
    p.drawText(rect, Qt::AlignCenter, audioBadgeLabel(ext));
}

QMessageBox::StandardButton showNativeMessage(QWidget *owner,
                                              QMessageBox::Icon icon,
                                              const QString &title,
                                              const QString &text,
                                              QMessageBox::StandardButtons buttons = QMessageBox::Ok,
                                              QMessageBox::StandardButton defaultButton = QMessageBox::NoButton)
{
    // Construct parentless so MainWindow's DarkTheme.qss does not cascade onto
    // the native Windows light dialog, then attach transient parent for z-order.
    QMessageBox box(icon, title, text, buttons, nullptr);
    box.setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    box.setWindowModality(Qt::ApplicationModal);
    if (defaultButton != QMessageBox::NoButton) {
        box.setDefaultButton(defaultButton);
    }
    QWidget *top = owner ? owner->window() : nullptr;
    if (top && platform::isWindowAlwaysOnTop(top)) {
        box.setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }
    box.winId();
    if (top && top->windowHandle() && box.windowHandle()) {
        box.windowHandle()->setTransientParent(top->windowHandle());
        box.adjustSize();
        const QPoint center = top->frameGeometry().center();
        box.move(center.x() - box.width() / 2, center.y() - box.height() / 2);
    }
    return static_cast<QMessageBox::StandardButton>(box.exec());
}

bool isReservedWindowsName(const QString &stem)
{
    const QString base = stem.section(QLatin1Char('.'), 0, 0).trimmed().toUpper();
    if (base == QLatin1String("CON") || base == QLatin1String("PRN")
        || base == QLatin1String("AUX") || base == QLatin1String("NUL")) {
        return true;
    }
    if (base.size() == 4
        && (base.startsWith(QLatin1String("COM")) || base.startsWith(QLatin1String("LPT")))
        && base[3] >= QLatin1Char('1') && base[3] <= QLatin1Char('9')) {
        return true;
    }
    return false;
}

class InlineRenameEdit final : public QLineEdit {
public:
    explicit InlineRenameEdit(QWidget *parent = nullptr)
        : QLineEdit(parent)
    {
        setObjectName(QStringLiteral("InlineRenameEdit"));
        setAccessibleName(QStringLiteral("Rename file"));
        setFrame(false);
        setStyleSheet(QStringLiteral(
            "QLineEdit#InlineRenameEdit {"
            "  background-color: #ffffff;"
            "  color: #0f172a;"
            "  border: 1px solid #2d92fe;"
            "  padding: 0 5px;"
            "  font-size: 12px;"
            "  selection-background-color: #0078d7;"
            "  selection-color: #ffffff;"
            "}"));
    }

    void setInitialFileName(const QString &fileName)
    {
        m_initialText = fileName;
        const int dot = fileName.lastIndexOf(QLatin1Char('.'));
        m_stemLen = (dot > 0) ? dot : static_cast<int>(fileName.size());
        m_pendingSelect = true;
        setText(fileName);
        applyStemSelection();
        QTimer::singleShot(0, this, [this]() {
            if (m_pendingSelect && text() == m_initialText) {
                applyStemSelection();
            }
        });
    }

protected:
    void focusInEvent(QFocusEvent *event) override
    {
        QLineEdit::focusInEvent(event);
        if (m_pendingSelect && text() == m_initialText) {
            applyStemSelection();
        }
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        m_pendingSelect = false;
        QLineEdit::keyPressEvent(event);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        m_pendingSelect = false;
        QLineEdit::mousePressEvent(event);
    }

private:
    void applyStemSelection()
    {
        setSelection(0, m_stemLen);
    }

    QString m_initialText;
    int m_stemLen = 0;
    bool m_pendingSelect = false;
};

} // namespace

namespace detail {

class InspectorPreviewWidget final : public QFrame {
public:
    explicit InspectorPreviewWidget(MediaKind kind, QWidget *parent = nullptr)
        : QFrame(parent)
        , m_kind(kind)
    {
        setObjectName(QStringLiteral("InspectorPreview"));
        setFixedSize(150, 113);
    }

    void showPlaceholder()
    {
        m_mode = Mode::Placeholder;
        m_image = QImage();
        m_audioExt.clear();
        update();
    }

    void showImage(const QImage &image)
    {
        if (image.isNull()) {
            showPlaceholder();
            return;
        }
        m_mode = Mode::Image;
        m_image = image;
        m_audioExt.clear();
        update();
    }

    void showAudio(const QString &extension)
    {
        m_mode = Mode::Audio;
        m_image = QImage();
        m_audioExt = extension;
        update();
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QFrame::paintEvent(event);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const QRect inner = rect().adjusted(1, 1, -1, -1);

        if (m_mode == Mode::Image && !m_image.isNull()) {
            p.fillRect(inner, QColor(0x00, 0x00, 0x00));
            drawScaledFit(p, inner, m_image);
        } else if (m_mode == Mode::Audio) {
            drawAudioCard(p, inner, m_audioExt, false);
        } else {
            drawGenericPlaceholder(p, inner, m_kind, 40, devicePixelRatioF());
        }
    }

private:
    enum class Mode { Placeholder, Image, Audio };

    MediaKind m_kind = MediaKind::Video;
    Mode m_mode = Mode::Placeholder;
    QImage m_image;
    QString m_audioExt;
};

class LibraryListModel final : public QAbstractListModel {
public:
    using RenameHandler = std::function<void(const QString &oldPath, const QString &newInput)>;

    explicit LibraryListModel(RenameHandler onRename, QObject *parent = nullptr)
        : QAbstractListModel(parent)
        , m_onRename(std::move(onRename))
    {
    }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override
    {
        return parent.isValid() ? 0 : static_cast<int>(m_items.size());
    }

    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || index.row() < 0 || index.row() >= m_items.size()) {
            return {};
        }
        const LibraryEntry &e = m_items.at(index.row());
        switch (role) {
        case Qt::DisplayRole:
        case Qt::EditRole:
        case FileNameRole:
            return e.fileName;
        case Qt::ToolTipRole:
            return QStringLiteral("%1\n%2").arg(e.fileName, platform::formatByteSize(e.fileSize));
        case FilePathRole:
            return e.filePath;
        case FileSizeRole:
            return e.fileSize;
        case ModifiedMsRole:
            return e.modifiedMs;
        case ExtensionRole:
            return e.extension;
        case KindRole:
            return static_cast<int>(e.kind);
        case ThumbnailRole:
            return e.thumbnail;
        case ProbedRole:
            return e.info.probed;
        case ValidRole:
            return e.info.valid;
        default:
            return {};
        }
    }

    bool setData(const QModelIndex &index, const QVariant &value, int role) override
    {
        if (role != Qt::EditRole || !index.isValid() || index.row() < 0 || index.row() >= m_items.size()) {
            return false;
        }
        if (m_onRename) {
            m_onRename(m_items.at(index.row()).filePath, value.toString());
        }
        return false;
    }

    Qt::ItemFlags flags(const QModelIndex &index) const override
    {
        if (!index.isValid()) {
            return Qt::NoItemFlags;
        }
        return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable;
    }

    void setEntries(QVector<LibraryEntry> items, LibrarySort sort)
    {
        sortEntries(items, sort);
        beginResetModel();
        m_items = std::move(items);
        rebuildIndex();
        endResetModel();
    }

    void updateEntry(const LibraryEntry &entry)
    {
        const QString key = LibraryIndex::canonicalKey(entry.filePath);
        const auto it = m_keyToRow.constFind(key);
        if (it == m_keyToRow.cend()) {
            return;
        }
        const int row = it.value();
        m_items[row] = entry;
        const QModelIndex idx = index(row, 0);
        emit dataChanged(idx, idx);
    }

    const LibraryEntry *entryAt(int row) const
    {
        if (row < 0 || row >= m_items.size()) {
            return nullptr;
        }
        return &m_items.at(row);
    }

    int rowOfKey(const QString &canonicalKey) const
    {
        return m_keyToRow.value(canonicalKey, -1);
    }

private:
    static void sortEntries(QVector<LibraryEntry> &items, LibrarySort sort)
    {
        QCollator coll;
        coll.setCaseSensitivity(Qt::CaseInsensitive);
        coll.setNumericMode(true);
        std::sort(items.begin(), items.end(), [sort, &coll](const LibraryEntry &a, const LibraryEntry &b) {
            if (sort == LibrarySort::Name) {
                const int cmp = coll.compare(a.fileName, b.fileName);
                if (cmp != 0) return cmp < 0;
                return a.modifiedMs > b.modifiedMs;
            }
            if (sort == LibrarySort::Size) {
                if (a.fileSize != b.fileSize) return a.fileSize > b.fileSize;
                if (a.modifiedMs != b.modifiedMs) return a.modifiedMs > b.modifiedMs;
                return coll.compare(a.fileName, b.fileName) < 0;
            }
            // Default: LibrarySort::Date (newest first)
            if (a.modifiedMs != b.modifiedMs) return a.modifiedMs > b.modifiedMs;
            return coll.compare(a.fileName, b.fileName) < 0;
        });
    }

    void rebuildIndex()
    {
        m_keyToRow.clear();
        m_keyToRow.reserve(m_items.size());
        for (int i = 0; i < m_items.size(); ++i) {
            m_keyToRow.insert(LibraryIndex::canonicalKey(m_items.at(i).filePath), i);
        }
    }

    QVector<LibraryEntry> m_items;
    QHash<QString, int> m_keyToRow;
    RenameHandler m_onRename;
};

class LibraryItemDelegate final : public QStyledItemDelegate {
public:
    explicit LibraryItemDelegate(MediaKind kind, QObject *parent = nullptr)
        : QStyledItemDelegate(parent)
        , m_kind(kind)
    {
    }

    void setGridMode(bool grid) { m_gridMode = grid; }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        return m_gridMode ? QSize(72, 72) : QSize(0, 30);
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);

        const bool selected = (option.state & QStyle::State_Selected) != 0;
        const bool hovered = (option.state & QStyle::State_MouseOver) != 0;
        const QImage thumb = index.data(ThumbnailRole).value<QImage>();
        const QString ext = index.data(ExtensionRole).toString();
        const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;

        if (m_gridMode) {
            const QRect tile = option.rect.adjusted(2, 2, -2, -2);
            QPainterPath clip;
            clip.addRoundedRect(QRectF(tile), 4.0, 4.0);
            painter->save();
            painter->setClipPath(clip);
            painter->fillRect(tile, QColor(0x02, 0x05, 0x0a));
            if (m_kind == MediaKind::Audio) {
                drawAudioCard(*painter, tile, ext, true);
            } else if (!thumb.isNull()) {
                drawScaledCrop(*painter, tile, thumb);
            } else {
                drawGenericPlaceholder(*painter, tile, m_kind, 26, dpr);
            }
            painter->restore();

            if (selected) {
                painter->setPen(QPen(QColor(0x2d, 0x92, 0xfe), 2.0));
                painter->setBrush(Qt::NoBrush);
                painter->drawRoundedRect(QRectF(tile).adjusted(1.0, 1.0, -1.0, -1.0), 3.5, 3.5);
            } else {
                painter->setPen(QPen(hovered ? QColor(0x64, 0x74, 0x8b) : QColor(0x33, 0x41, 0x55), 1.0));
                painter->setBrush(Qt::NoBrush);
                painter->drawRoundedRect(QRectF(tile).adjusted(0.5, 0.5, -0.5, -0.5), 4.0, 4.0);
            }
            painter->restore();
            return;
        }

        const QRect r = option.rect;
        const QRect thumbRect(r.left() + 8, r.top() + (r.height() - 20) / 2, 28, 20);
        const QRect barRect(r.left() + 42, r.top() + 2, qMax(20, r.width() - 48), r.height() - 4);

        if (selected) {
            painter->fillRect(barRect, QColor(0x32, 0x45, 0x5e));
        } else if (hovered) {
            painter->fillRect(barRect, QColor(255, 255, 255, 13));
        }

        if (m_kind == MediaKind::Audio) {
            drawSmallAudioBadge(*painter, thumbRect, ext);
        } else if (!thumb.isNull()) {
            painter->fillRect(thumbRect, QColor(0x00, 0x00, 0x00));
            drawScaledFit(*painter, thumbRect.adjusted(1, 1, -1, -1), thumb);
            painter->setPen(QPen(selected ? QColor(0x47, 0xa3, 0xff) : QColor(0x3c, 0x4e, 0x66), 1.0));
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(thumbRect.adjusted(0, 0, -1, -1));
        } else {
            painter->fillRect(thumbRect, QColor(0x0c, 0x13, 0x1e));
            const QString iconName = (m_kind == MediaKind::Image)
                                         ? QStringLiteral("settings-image")
                                         : QStringLiteral("film-placeholder");
            const QColor tint = (m_kind == MediaKind::Image) ? QColor(142, 186, 148) : QColor(148, 178, 214);
            const QPixmap pm = loadTintedSvg(iconName, {14, 14}, tint, dpr);
            painter->drawPixmap(thumbRect.x() + 7, thumbRect.y() + 3, pm);
            painter->setPen(QPen(QColor(0x3c, 0x4e, 0x66), 1.0));
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(thumbRect.adjusted(0, 0, -1, -1));
        }

        QFont font = option.font;
        font.setFamily(QStringLiteral("Segoe UI"));
        font.setPixelSize(12);
        painter->setFont(font);
        const QFontMetrics fm(font);

        const QString sizeText = platform::formatByteSize(index.data(FileSizeRole).toLongLong());
        const int sizeW = fm.horizontalAdvance(sizeText);
        const QRect sizeRect(barRect.right() - sizeW - 8, barRect.top(), sizeW + 2, barRect.height());
        painter->setPen(selected ? QColor(0xe2, 0xe8, 0xf0) : QColor(0xcb, 0xd5, 0xe1));
        painter->drawText(sizeRect, Qt::AlignRight | Qt::AlignVCenter, sizeText);

        const QString fileName = index.data(FileNameRole).toString();
        const int nameAvail = qMax(10, sizeRect.left() - (barRect.left() + 8) - 10);
        const QRect nameRect(barRect.left() + 8, barRect.top(), nameAvail, barRect.height());
        const QString elided = fm.elidedText(fileName, Qt::ElideRight, nameAvail);
        painter->setPen(selected ? QColor(0xf8, 0xfa, 0xfc) : QColor(0xe2, 0xe8, 0xf0));
        painter->drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter, elided);

        painter->restore();
    }

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        return new InlineRenameEdit(parent);
    }

    void setEditorData(QWidget *editor, const QModelIndex &index) const override
    {
        if (auto *edit = dynamic_cast<InlineRenameEdit *>(editor)) {
            edit->setInitialFileName(index.data(Qt::EditRole).toString());
        }
    }

    void setModelData(QWidget *editor, QAbstractItemModel *model, const QModelIndex &index) const override
    {
        if (auto *edit = dynamic_cast<QLineEdit *>(editor)) {
            model->setData(index, edit->text(), Qt::EditRole);
        }
    }

    void updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option, const QModelIndex &) const override
    {
        const QRect r = option.rect;
        if (!m_gridMode) {
            editor->setGeometry(QRect(r.left() + 42, r.top() + 2, qMax(80, r.width() - 48), r.height() - 4));
            return;
        }
        const QWidget *vp = editor->parentWidget();
        const int vpW = vp ? vp->width() : 400;
        const int vpH = vp ? vp->height() : 280;
        const int w = qMin(180, qMax(90, vpW - 8));
        const int x = qBound(4, r.center().x() - w / 2, qMax(4, vpW - w - 4));
        const int y = qBound(4, r.bottom() - 24, qMax(4, vpH - 28));
        editor->setGeometry(QRect(x, y, w, 24));
    }

private:
    MediaKind m_kind = MediaKind::Video;
    bool m_gridMode = false;
};

class LibraryListView final : public QListView {
public:
    struct Callbacks {
        std::function<void()> onDelete;
        std::function<void()> onRename;
        std::function<void()> onActivate;
        std::function<void()> onRefresh;
        std::function<void()> onSelectAll;
    };

    explicit LibraryListView(Callbacks cb, QWidget *parent = nullptr)
        : QListView(parent)
        , m_cb(std::move(cb))
    {
        setObjectName(QStringLiteral("LibraryListView"));
        setFrameShape(QFrame::NoFrame);
        setSelectionMode(QAbstractItemView::ExtendedSelection);
        setSelectionBehavior(QAbstractItemView::SelectItems);
        setEditTriggers(QAbstractItemView::EditKeyPressed);
        setDragEnabled(false);
        setUniformItemSizes(true);
        setMouseTracking(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        setContextMenuPolicy(Qt::CustomContextMenu);
        setFocusPolicy(Qt::StrongFocus);
        viewport()->setAutoFillBackground(false);
    }

    bool isEditingNow() const { return state() == QAbstractItemView::EditingState; }
    void applyMargins(int left, int top, int right, int bottom) { setViewportMargins(left, top, right, bottom); }

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        if (isEditingNow()) {
            QListView::keyPressEvent(event);
            return;
        }
        if (event->key() == Qt::Key_Delete && event->modifiers() == Qt::NoModifier) {
            if (m_cb.onDelete) m_cb.onDelete();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_F2 && event->modifiers() == Qt::NoModifier) {
            if (m_cb.onRename) m_cb.onRename();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_F5 && event->modifiers() == Qt::NoModifier) {
            if (m_cb.onRefresh) m_cb.onRefresh();
            event->accept();
            return;
        }
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
            && event->modifiers() == Qt::NoModifier) {
            if (m_cb.onActivate) m_cb.onActivate();
            event->accept();
            return;
        }
        if (event->matches(QKeySequence::SelectAll)) {
            if (m_cb.onSelectAll) m_cb.onSelectAll();
            event->accept();
            return;
        }
        QListView::keyPressEvent(event);
    }

private:
    Callbacks m_cb;
};

} // namespace detail

LibraryView::LibraryView(MediaKind kind, AppState *state, LibraryIndex *index, QWidget *parent)
    : QWidget(parent)
    , m_kind(kind)
    , m_state(state)
    , m_index(index)
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(20, 0, 20, 16);
    outer->setSpacing(0);

    auto *topDiv = new QFrame(this);
    topDiv->setObjectName(QStringLiteral("HorizontalDivider"));
    outer->addWidget(topDiv);
    outer->addSpacing(8);

    auto *cols = new QHBoxLayout();
    cols->setSpacing(20);

    // Left list pane (x 20..459 -> width 440)
    auto *left = new QVBoxLayout();
    left->setSpacing(6);

    auto *bar = new QHBoxLayout();
    bar->setSpacing(4);

    m_rootPathBtn = new QPushButton(this);
    m_rootPathBtn->setObjectName(QStringLiteral("LibraryPathBtn"));
    m_rootPathBtn->setCursor(Qt::PointingHandCursor);
    m_rootPathBtn->setFlat(true);
    m_rootPathBtn->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    connect(m_rootPathBtn, &QPushButton::clicked, this, [this]() {
        if (!m_index) return;
        if (!m_index->currentSubfolderName().isEmpty()) {
            m_index->setSubfolder({});
        } else {
            platform::openFolderInExplorer(m_index->currentFolder());
        }
    });
    bar->addWidget(m_rootPathBtn);

    m_subMenuBtn = new QToolButton(this);
    m_subMenuBtn->setObjectName(QStringLiteral("LibrarySubBtn"));
    m_subMenuBtn->setText(QStringLiteral(">"));
    m_subMenuBtn->setFixedSize(16, 20);
    m_subMenuBtn->setCursor(Qt::PointingHandCursor);
    m_subMenuBtn->setToolTip(QStringLiteral("Browse subfolders"));
    m_subMenuBtn->setAccessibleName(QStringLiteral("Browse subfolders"));
    connect(m_subMenuBtn, &QToolButton::clicked, this, &LibraryView::showSubfolderMenu);
    bar->addWidget(m_subMenuBtn);

    m_subPathLabel = new QLabel(this);
    m_subPathLabel->setObjectName(QStringLiteral("LibrarySubLabel"));
    m_subPathLabel->setVisible(false);
    m_subPathLabel->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    bar->addWidget(m_subPathLabel);

    m_folderBtn = new QToolButton(this);
    m_folderBtn->setObjectName(QStringLiteral("ToolbarIconBtn"));
    m_folderBtn->setFixedSize(22, 22);
    m_folderBtn->setIcon(makeTintedIcon(QStringLiteral("folder"), {14, 14}, QColor(0x94, 0xa3, 0xb8)));
    m_folderBtn->setIconSize({14, 14});
    m_folderBtn->setToolTip(QStringLiteral("Change output folder"));
    m_folderBtn->setAccessibleName(QStringLiteral("Change output folder"));
    m_folderBtn->setCursor(Qt::PointingHandCursor);
    connect(m_folderBtn, &QToolButton::clicked, this, &LibraryView::chooseFolder);
    bar->addWidget(m_folderBtn);

    bar->addStretch(1);

    m_listBtn = new QToolButton(this);
    m_listBtn->setObjectName(QStringLiteral("ToolbarIconBtn"));
    m_listBtn->setFixedSize(24, 22);
    m_listBtn->setIconSize({14, 14});
    m_listBtn->setToolTip(QStringLiteral("List view"));
    m_listBtn->setAccessibleName(QStringLiteral("List view"));
    m_listBtn->setCursor(Qt::PointingHandCursor);
    connect(m_listBtn, &QToolButton::clicked, this, [this]() {
        m_state->updateSettings([](Settings &s) { s.ui.libraryGridView = false; });
    });
    bar->addWidget(m_listBtn);

    m_gridBtn = new QToolButton(this);
    m_gridBtn->setObjectName(QStringLiteral("ToolbarIconBtn"));
    m_gridBtn->setFixedSize(24, 22);
    m_gridBtn->setIconSize({14, 14});
    m_gridBtn->setToolTip(QStringLiteral("Thumbnail view"));
    m_gridBtn->setAccessibleName(QStringLiteral("Thumbnail view"));
    m_gridBtn->setCursor(Qt::PointingHandCursor);
    connect(m_gridBtn, &QToolButton::clicked, this, [this]() {
        m_state->updateSettings([](Settings &s) { s.ui.libraryGridView = true; });
    });
    bar->addWidget(m_gridBtn);
    left->addLayout(bar);

    auto *listFrame = new QWidget(this);
    listFrame->setObjectName(QStringLiteral("LibraryListFrame"));
    listFrame->setAttribute(Qt::WA_StyledBackground, true);
    auto *ll = new QVBoxLayout(listFrame);
    ll->setContentsMargins(0, 0, 0, 0);
    ll->setSpacing(0);

    m_model = new detail::LibraryListModel(
        [this](const QString &oldPath, const QString &newInput) {
            // Defer past closeEditor() so showing a modal conflict dialog cannot
            // re-enter commitData() or outlive the inline QLineEdit.
            QMetaObject::invokeMethod(
                this,
                [this, oldPath, newInput]() { performRename(oldPath, newInput); },
                Qt::QueuedConnection);
        },
        this);

    m_delegate = new detail::LibraryItemDelegate(m_kind, this);

    detail::LibraryListView::Callbacks cb;
    cb.onDelete = [this]() { deleteSelected(); };
    cb.onRename = [this]() { startRenameSelected(); };
    cb.onActivate = [this]() { activateSelected(); };
    cb.onRefresh = [this]() {
        if (m_index) m_index->refreshNow(true);
    };
    cb.onSelectAll = [this]() { selectAllItems(); };

    m_listView = new detail::LibraryListView(std::move(cb), listFrame);
    if (m_kind == MediaKind::Video) {
        m_listView->setAccessibleName(QStringLiteral("Videos list"));
    } else if (m_kind == MediaKind::Audio) {
        m_listView->setAccessibleName(QStringLiteral("Audios list"));
    } else {
        m_listView->setAccessibleName(QStringLiteral("Images list"));
    }
    m_listView->setModel(m_model);
    m_listView->setItemDelegate(m_delegate);
    connect(m_delegate, &QAbstractItemDelegate::closeEditor, this, [this]() {
        if (m_pendingReload) {
            m_pendingReload = false;
            QMetaObject::invokeMethod(this, [this]() { reloadEntries(); }, Qt::QueuedConnection);
        }
    });
    ll->addWidget(m_listView, 1);

    auto *vpLayout = new QVBoxLayout(m_listView->viewport());
    vpLayout->setContentsMargins(16, 16, 16, 16);
    QString kindWord = QStringLiteral("videos");
    if (m_kind == MediaKind::Audio) kindWord = QStringLiteral("audios");
    else if (m_kind == MediaKind::Image) kindWord = QStringLiteral("images");
    m_emptyLabel = new QLabel(QStringLiteral("No %1 found in this folder.").arg(kindWord), m_listView->viewport());
    m_emptyLabel->setObjectName(QStringLiteral("MutedNote"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    vpLayout->addWidget(m_emptyLabel);

    left->addWidget(listFrame, 1);

    connect(m_listView->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this]() {
        const QStringList sel = selectedPaths();
        if (sel.size() == 1 && m_index) {
            m_index->prioritize(sel.first());
        }
        updateInspector();
        updateFooter();
    });
    connect(m_listView, &QListView::doubleClicked, this, [this](const QModelIndex &idx) {
        if (idx.isValid()) {
            activateSelected();
        }
    });
    connect(m_listView, &QWidget::customContextMenuRequested, this, &LibraryView::showContextMenu);

    auto *footer = new QHBoxLayout();
    footer->setContentsMargins(4, 2, 0, 0);
    m_statusLabel = new QLabel(this);
    m_statusLabel->setObjectName(QStringLiteral("LibraryStatusLabel"));
    m_statusLabel->setTextFormat(Qt::PlainText);
    footer->addWidget(m_statusLabel);
    footer->addStretch();

    m_sortBtn = new QPushButton(QStringLiteral(" Sort by Date"), this);
    m_sortBtn->setObjectName(QStringLiteral("QuickLinkBtn"));
    m_sortBtn->setIcon(makeTintedIcon(QStringLiteral("view-list"), {12, 12}, QColor(0x94, 0xa3, 0xb8)));
    m_sortBtn->setIconSize({12, 12});
    m_sortBtn->setCursor(Qt::PointingHandCursor);
    connect(m_sortBtn, &QPushButton::clicked, this, &LibraryView::showSortMenu);
    footer->addWidget(m_sortBtn);
    left->addLayout(footer);

    cols->addLayout(left, 1);

    // Right inspector pane (x 479..629 -> width 150)
    auto *right = new QVBoxLayout();
    right->setSpacing(0);

    m_preview = new detail::InspectorPreviewWidget(m_kind, this);
    right->addWidget(m_preview);
    right->addSpacing(12);

    auto *infoHeading = new QLabel(QStringLiteral("Media info"), this);
    infoHeading->setStyleSheet(QStringLiteral("color:#e2e8f0; font-size:12px; font-weight:600;"));
    right->addWidget(infoHeading);
    right->addSpacing(6);

    auto *infoDiv = new QFrame(this);
    infoDiv->setObjectName(QStringLiteral("HorizontalDivider"));
    right->addWidget(infoDiv);
    right->addSpacing(10);

    m_infoLabel = new QLabel(QStringLiteral("-"), this);
    m_infoLabel->setObjectName(QStringLiteral("MediaInfoLabel"));
    m_infoLabel->setTextFormat(Qt::PlainText);
    m_infoLabel->setWordWrap(true);
    m_infoLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_infoLabel->setFixedWidth(150);
    right->addWidget(m_infoLabel);
    right->addStretch();

    // Trash button only (cloud upload omitted per project scope).
    auto *iconRow = new QHBoxLayout();
    iconRow->addStretch();
    m_trashBtn = new QToolButton(this);
    m_trashBtn->setObjectName(QStringLiteral("ToolbarIconBtn"));
    m_trashBtn->setFixedSize(26, 26);
    m_trashBtn->setIcon(makeStatefulIcon(QStringLiteral("trash"), {16, 16},
                                         QColor(0xcb, 0xd5, 0xe1), QColor(0x52, 0x62, 0x77)));
    m_trashBtn->setIconSize({16, 16});
    m_trashBtn->setEnabled(false);
    m_trashBtn->setToolTip(QStringLiteral("Delete (Del)"));
    m_trashBtn->setAccessibleName(QStringLiteral("Delete"));
    m_trashBtn->setCursor(Qt::PointingHandCursor);
    connect(m_trashBtn, &QToolButton::clicked, this, &LibraryView::deleteSelected);
    iconRow->addWidget(m_trashBtn);
    right->addLayout(iconRow);
    right->addSpacing(6);

    m_primaryBtn = new QPushButton(m_kind == MediaKind::Image ? QStringLiteral("Open") : QStringLiteral("Play"), this);
    m_primaryBtn->setObjectName(QStringLiteral("ActionBtn"));
    m_primaryBtn->setFixedSize(150, 29);
    m_primaryBtn->setEnabled(false);
    m_primaryBtn->setCursor(Qt::PointingHandCursor);
    connect(m_primaryBtn, &QPushButton::clicked, this, &LibraryView::activateSelected);
    right->addWidget(m_primaryBtn);
    right->addSpacing(6);

    m_editBtn = new QPushButton(QStringLiteral("Edit"), this);
    m_editBtn->setObjectName(QStringLiteral("ActionBtn"));
    m_editBtn->setFixedSize(150, 29);
    m_editBtn->setEnabled(false);
    m_editBtn->setCursor(Qt::PointingHandCursor);
    connect(m_editBtn, &QPushButton::clicked, this, &LibraryView::editSelected);
    right->addWidget(m_editBtn);

    cols->addLayout(right);
    outer->addLayout(cols, 1);

    if (m_index) {
        connect(m_index, &LibraryIndex::folderChanged, this, [this]() {
            refreshPathBar();
        });
        connect(m_index, &LibraryIndex::entriesChanged, this, [this](MediaKind changedKind) {
            if (changedKind == m_kind) {
                reloadEntries();
            }
        });
        connect(m_index, &LibraryIndex::entryUpdated, this, [this](MediaKind updatedKind, const QString &filePath) {
            if (updatedKind != m_kind || !m_index) {
                return;
            }
            LibraryEntry entry;
            if (!m_index->findEntry(filePath, &entry)) {
                return;
            }
            m_model->updateEntry(entry);
            const QStringList sel = selectedPaths();
            if (sel.size() == 1 && LibraryIndex::canonicalKey(sel.first()) == LibraryIndex::canonicalKey(filePath)) {
                updateInspector();
            }
        });
        connect(m_index, &LibraryIndex::entryRenamed, this,
                [this](MediaKind oldKind, MediaKind newKind, const QString &oldPath, const QString &newPath) {
                    if (oldKind != m_kind && newKind != m_kind) {
                        return;
                    }
                    const QString oldKey = LibraryIndex::canonicalKey(oldPath);
                    bool wasSelected = false;
                    for (const QString &p : selectedPaths()) {
                        if (LibraryIndex::canonicalKey(p) == oldKey) {
                            wasSelected = true;
                            break;
                        }
                    }
                    if (newKind == m_kind && wasSelected) {
                        reloadEntries(newPath);
                    } else {
                        reloadEntries();
                    }
                });
    }

    connect(m_state, &AppState::settingsChanged, this, &LibraryView::refreshFromState);

    m_lastSort = m_state->settings().ui.librarySort;
    m_gridMode = !m_state->settings().ui.libraryGridView; // force initial updateViewMode()
    refreshFromState();
    reloadEntries();
}

void LibraryView::refreshFromState()
{
    const Settings &s = m_state->settings();
    refreshPathBar();

    const QColor active(0x47, 0xa3, 0xff);
    const QColor idle(0x94, 0xa3, 0xb8);
    m_listBtn->setIcon(makeTintedIcon(QStringLiteral("view-list"), {14, 14}, s.ui.libraryGridView ? idle : active));
    m_gridBtn->setIcon(makeTintedIcon(QStringLiteral("view-grid"), {14, 14}, s.ui.libraryGridView ? active : idle));

    switch (s.ui.librarySort) {
    case LibrarySort::Date:
        m_sortBtn->setText(QStringLiteral(" Sort by Date"));
        break;
    case LibrarySort::Name:
        m_sortBtn->setText(QStringLiteral(" Sort by Name"));
        break;
    case LibrarySort::Size:
        m_sortBtn->setText(QStringLiteral(" Sort by Size"));
        break;
    }

    updateViewMode(s.ui.libraryGridView);

    if (m_lastSort != s.ui.librarySort) {
        m_lastSort = s.ui.librarySort;
        reloadEntries();
    } else {
        updateFooter();
    }
}

void LibraryView::refreshPathBar()
{
    const QString root = m_index && !m_index->rootFolder().isEmpty()
                             ? m_index->rootFolder()
                             : m_state->settings().general.outputFolder;
    const QString sub = m_index ? m_index->currentSubfolderName() : QString();
    const bool hasSub = !sub.isEmpty();

    const int maxRootPx = hasSub ? 210 : 308;
    m_rootPathBtn->setText(m_rootPathBtn->fontMetrics().elidedText(root, Qt::ElideMiddle, maxRootPx));
    m_rootPathBtn->setToolTip(hasSub ? QStringLiteral("Return to %1").arg(root) : root);

    m_subPathLabel->setVisible(hasSub);
    if (hasSub) {
        m_subPathLabel->setText(m_subPathLabel->fontMetrics().elidedText(sub, Qt::ElideMiddle, 96));
        m_subPathLabel->setToolTip(m_index->currentFolder());
    }
}

void LibraryView::updateViewMode(bool grid)
{
    if (m_gridMode == grid) {
        return;
    }
    m_gridMode = grid;
    m_delegate->setGridMode(grid);

    if (grid) {
        m_listView->setViewMode(QListView::IconMode);
        m_listView->setFlow(QListView::LeftToRight);
        m_listView->setWrapping(true);
        m_listView->setResizeMode(QListView::Adjust);
        m_listView->setMovement(QListView::Static);
        m_listView->setSpacing(0);
        m_listView->setGridSize(QSize(80, 80));
        m_listView->applyMargins(8, 8, 8, 8);
    } else {
        m_listView->setViewMode(QListView::ListMode);
        m_listView->setFlow(QListView::TopToBottom);
        m_listView->setWrapping(false);
        m_listView->setResizeMode(QListView::Adjust);
        m_listView->setMovement(QListView::Static);
        m_listView->setSpacing(0);
        m_listView->setGridSize(QSize());
        m_listView->applyMargins(0, 4, 0, 4);
    }
    m_listView->doItemsLayout();
    m_listView->viewport()->update();
    updateFooter();
}

void LibraryView::reloadEntries(const QString &selectPathOverride)
{
    if (!m_index || !m_model) {
        return;
    }
    if (selectPathOverride.isEmpty() && m_listView && m_listView->isEditingNow()) {
        m_pendingReload = true;
        return;
    }
    m_pendingReload = false;

    QSet<QString> keepKeys;
    QString keepCurrent;
    if (!selectPathOverride.isEmpty()) {
        keepCurrent = LibraryIndex::canonicalKey(selectPathOverride);
        keepKeys.insert(keepCurrent);
    } else {
        keepCurrent = LibraryIndex::canonicalKey(currentPath());
        for (const QString &p : selectedPaths()) {
            keepKeys.insert(LibraryIndex::canonicalKey(p));
        }
    }

    QVector<LibraryEntry> items = m_index->entriesFor(m_kind);
    m_model->setEntries(std::move(items), m_state->settings().ui.librarySort);
    m_emptyLabel->setVisible(m_model->rowCount() == 0);

    restoreSelection(keepKeys, keepCurrent);
    updateInspector();
    updateFooter();
}

void LibraryView::restoreSelection(const QSet<QString> &keys, const QString &preferredCurrentKey)
{
    QItemSelectionModel *sel = m_listView->selectionModel();
    if (!sel) {
        return;
    }
    sel->clearSelection();
    if (keys.isEmpty()) {
        sel->setCurrentIndex(QModelIndex(), QItemSelectionModel::NoUpdate);
        return;
    }

    QItemSelection selection;
    int firstRow = -1;
    for (const QString &key : keys) {
        const int row = m_model->rowOfKey(key);
        if (row >= 0) {
            const QModelIndex idx = m_model->index(row, 0);
            selection.select(idx, idx);
            if (firstRow < 0 || row < firstRow) {
                firstRow = row;
            }
        }
    }
    if (!selection.isEmpty()) {
        sel->select(selection, QItemSelectionModel::Select);
        int curRow = m_model->rowOfKey(preferredCurrentKey);
        if (curRow < 0) {
            curRow = firstRow;
        }
        if (curRow >= 0) {
            const QModelIndex curIdx = m_model->index(curRow, 0);
            sel->setCurrentIndex(curIdx, QItemSelectionModel::Current);
            m_listView->scrollTo(curIdx, QAbstractItemView::EnsureVisible);
        }
    } else {
        sel->setCurrentIndex(QModelIndex(), QItemSelectionModel::NoUpdate);
    }
}

void LibraryView::updateInspector()
{
    const QModelIndexList idxs = m_listView->selectionModel()
                                     ? m_listView->selectionModel()->selectedIndexes()
                                     : QModelIndexList{};
    const int count = static_cast<int>(idxs.size());
    m_trashBtn->setEnabled(count >= 1);
    m_primaryBtn->setEnabled(count == 1);
    m_editBtn->setEnabled(count == 1);

    if (count == 0) {
        m_preview->showPlaceholder();
        m_infoLabel->setText(QStringLiteral("-"));
        m_infoLabel->setStyleSheet(QStringLiteral("color:#8295ae; font-size:12px;"));
        return;
    }
    if (count > 1) {
        m_preview->showPlaceholder();
        m_infoLabel->setText(QStringLiteral("%1 selected").arg(count));
        m_infoLabel->setStyleSheet(QStringLiteral("color:#cbd5e1; font-size:12px;"));
        return;
    }

    const LibraryEntry *entry = m_model->entryAt(idxs.first().row());
    if (!entry) {
        m_preview->showPlaceholder();
        m_infoLabel->setText(QStringLiteral("-"));
        m_infoLabel->setStyleSheet(QStringLiteral("color:#8295ae; font-size:12px;"));
        return;
    }

    if (m_kind == MediaKind::Audio) {
        m_preview->showAudio(entry->extension);
    } else if (!entry->thumbnail.isNull()) {
        m_preview->showImage(entry->thumbnail);
    } else {
        m_preview->showPlaceholder();
    }

    const QString text = entry->info.formatInspectorText(entry->fileSize);
    m_infoLabel->setText(text);
    const bool muted = !entry->info.probed || !entry->info.valid;
    m_infoLabel->setStyleSheet(muted ? QStringLiteral("color:#8295ae; font-size:12px;")
                                     : QStringLiteral("color:#cbd5e1; font-size:12px;"));
}

void LibraryView::updateFooter()
{
    const QModelIndexList idxs = m_listView->selectionModel()
                                     ? m_listView->selectionModel()->selectedIndexes()
                                     : QModelIndexList{};
    const int count = static_cast<int>(idxs.size());
    if (count == 0) {
        m_statusLabel->clear();
        m_statusLabel->setToolTip({});
        return;
    }
    if (count == 1 && m_gridMode) {
        const LibraryEntry *entry = m_model->entryAt(idxs.first().row());
        if (entry) {
            m_statusLabel->setText(m_statusLabel->fontMetrics().elidedText(entry->fileName, Qt::ElideMiddle, 290));
            m_statusLabel->setToolTip(entry->fileName);
            return;
        }
    }
    m_statusLabel->setToolTip({});
    m_statusLabel->setText(count == 1 ? QStringLiteral("1 item selected")
                                      : QStringLiteral("%1 items selected").arg(count));
}

void LibraryView::chooseFolder()
{
    const QString current = m_state->settings().general.outputFolder;
    const QString chosen = QFileDialog::getExistingDirectory(this, QStringLiteral("Select Output Folder"), current);
    if (!chosen.isEmpty()) {
        m_state->updateSettings([chosen](Settings &s) {
            s.general.outputFolder = QDir::toNativeSeparators(chosen);
        });
    }
}

void LibraryView::showSubfolderMenu()
{
    if (!m_index) {
        return;
    }
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("LibraryMenu"));

    const QString curSub = m_index->currentSubfolderName();
    if (!curSub.isEmpty()) {
        QAction *rootAct = menu.addAction(QStringLiteral("Output folder"));
        connect(rootAct, &QAction::triggered, this, [this]() { m_index->setSubfolder({}); });
        menu.addSeparator();
    }

    const QStringList subs = m_index->immediateSubfolders();
    if (subs.isEmpty()) {
        QAction *noneAct = menu.addAction(QStringLiteral("No subfolders"));
        noneAct->setEnabled(false);
    } else {
        for (const QString &sub : subs) {
            QAction *a = menu.addAction(sub);
            a->setCheckable(true);
            a->setChecked(QString::compare(sub, curSub, Qt::CaseInsensitive) == 0);
            connect(a, &QAction::triggered, this, [this, sub]() { m_index->setSubfolder(sub); });
        }
    }

    menu.addSeparator();
    QAction *openAct = menu.addAction(QStringLiteral("Open output folder"));
    connect(openAct, &QAction::triggered, this, [this]() {
        platform::openFolderInExplorer(m_index->currentFolder());
    });

    menu.exec(m_subMenuBtn->mapToGlobal(QPoint(0, m_subMenuBtn->height())));
}

void LibraryView::showSortMenu()
{
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("LibraryMenu"));
    auto addSort = [&](const QString &text, LibrarySort sort) {
        QAction *a = menu.addAction(text);
        a->setCheckable(true);
        a->setChecked(m_state->settings().ui.librarySort == sort);
        connect(a, &QAction::triggered, this, [this, sort]() {
            m_state->updateSettings([sort](Settings &s) { s.ui.librarySort = sort; });
        });
    };
    addSort(QStringLiteral("Sort by Date"), LibrarySort::Date);
    addSort(QStringLiteral("Sort by Name"), LibrarySort::Name);
    addSort(QStringLiteral("Sort by Size"), LibrarySort::Size);
    menu.exec(m_sortBtn->mapToGlobal(QPoint(0, -menu.sizeHint().height())));
}

void LibraryView::showContextMenu(const QPoint &viewportPos)
{
    if (m_listView->isEditingNow()) {
        return;
    }

    const QModelIndex hit = m_listView->indexAt(viewportPos);
    QItemSelectionModel *sel = m_listView->selectionModel();
    if (hit.isValid() && sel && !sel->isSelected(hit)) {
        sel->setCurrentIndex(hit, QItemSelectionModel::ClearAndSelect);
    }

    const QStringList paths = selectedPaths();
    const int selCount = static_cast<int>(paths.size());
    const int total = m_model->rowCount();

    QMenu menu(this);
    menu.setObjectName(QStringLiteral("LibraryMenu"));

    if (hit.isValid() && selCount > 0) {
        QAction *primary = menu.addAction(m_kind == MediaKind::Image ? QStringLiteral("Open") : QStringLiteral("Play"));
        primary->setEnabled(selCount == 1);
        connect(primary, &QAction::triggered, this, &LibraryView::activateSelected);

        // Bandicam exposes Edit inside the Video context menu only; Audio and
        // Image retain Edit on the right-hand inspector pane (B129/B349/B351).
        if (m_kind == MediaKind::Video) {
            QAction *editAct = menu.addAction(QStringLiteral("Edit"));
            editAct->setEnabled(selCount == 1);
            connect(editAct, &QAction::triggered, this, &LibraryView::editSelected);
        }

        menu.addSeparator();

        QAction *renameAct = menu.addAction(QStringLiteral("Rename"));
        renameAct->setShortcut(QKeySequence(Qt::Key_F2));
        renameAct->setShortcutVisibleInContextMenu(true);
        renameAct->setEnabled(selCount == 1);
        connect(renameAct, &QAction::triggered, this, &LibraryView::startRenameSelected);

        QAction *delAct = menu.addAction(QStringLiteral("Delete"));
        delAct->setShortcut(QKeySequence::Delete);
        delAct->setShortcutVisibleInContextMenu(true);
        delAct->setEnabled(selCount >= 1);
        connect(delAct, &QAction::triggered, this, &LibraryView::deleteSelected);

        QAction *allAct = menu.addAction(QStringLiteral("Select all"));
        allAct->setShortcut(QKeySequence::SelectAll);
        allAct->setShortcutVisibleInContextMenu(true);
        allAct->setEnabled(total > 0);
        connect(allAct, &QAction::triggered, this, &LibraryView::selectAllItems);

        menu.addSeparator();

        QAction *folderAct = menu.addAction(QStringLiteral("Open output folder"));
        connect(folderAct, &QAction::triggered, this, [this, paths]() {
            if (paths.size() == 1) {
                platform::revealFileInExplorer(paths.first());
            } else if (m_index) {
                platform::openFolderInExplorer(m_index->currentFolder());
            }
        });
    } else {
        QAction *allAct = menu.addAction(QStringLiteral("Select all"));
        allAct->setShortcut(QKeySequence::SelectAll);
        allAct->setShortcutVisibleInContextMenu(true);
        allAct->setEnabled(total > 0);
        connect(allAct, &QAction::triggered, this, &LibraryView::selectAllItems);

        QAction *refreshAct = menu.addAction(QStringLiteral("Refresh"));
        refreshAct->setShortcut(QKeySequence(Qt::Key_F5));
        refreshAct->setShortcutVisibleInContextMenu(true);
        connect(refreshAct, &QAction::triggered, this, [this]() {
            if (m_index) m_index->refreshNow(true);
        });

        menu.addSeparator();

        QAction *folderAct = menu.addAction(QStringLiteral("Open output folder"));
        connect(folderAct, &QAction::triggered, this, [this]() {
            if (m_index) platform::openFolderInExplorer(m_index->currentFolder());
        });
    }

    menu.exec(m_listView->viewport()->mapToGlobal(viewportPos));
}

void LibraryView::startRenameSelected()
{
    if (m_modalBusy || m_listView->isEditingNow()) {
        return;
    }
    const QModelIndexList idxs = m_listView->selectionModel()
                                     ? m_listView->selectionModel()->selectedIndexes()
                                     : QModelIndexList{};
    if (idxs.size() != 1) {
        return;
    }
    const QModelIndex idx = idxs.first();
    m_listView->setCurrentIndex(idx);
    m_listView->scrollTo(idx, QAbstractItemView::EnsureVisible);
    m_listView->edit(idx);
}

void LibraryView::performRename(const QString &oldPath, const QString &rawInput)
{
    if (m_modalBusy || oldPath.isEmpty()) {
        return;
    }
    m_modalBusy = true;
    const auto unlock = qScopeGuard([this]() { m_modalBusy = false; });

    const QFileInfo oldFi(oldPath);
    if (!oldFi.exists()) {
        if (m_index) m_index->refreshNow(false);
        return;
    }

    const QString origName = oldFi.fileName();
    const int origDot = origName.lastIndexOf(QLatin1Char('.'));
    const QString origDotExt = (origDot > 0) ? origName.mid(origDot) : QString();

    QString input = rawInput.trimmed();
    if (input.isEmpty()) {
        showNativeMessage(this, QMessageBox::Warning, QStringLiteral("Obscam"),
                          QStringLiteral("File name cannot be empty."));
        m_listView->setFocus();
        return;
    }
    if (!origDotExt.isEmpty() && !input.contains(QLatin1Char('.'))) {
        input += origDotExt;
    }
    if (QString::compare(input, origName, Qt::CaseSensitive) == 0) {
        return;
    }

    const QString stem = LibraryIndex::stemOf(input).trimmed();
    if (stem.isEmpty() || input == QLatin1String(".") || input == QLatin1String("..")
        || input.endsWith(QLatin1Char('.'))) {
        showNativeMessage(this, QMessageBox::Warning, QStringLiteral("Obscam"),
                          QStringLiteral("The file name is invalid."));
        m_listView->setFocus();
        return;
    }

    static const QRegularExpression kIllegal(QStringLiteral(R"([<>:"/\\|?*\x00-\x1F])"));
    if (kIllegal.match(input).hasMatch()) {
        showNativeMessage(this, QMessageBox::Warning, QStringLiteral("Obscam"),
                          QStringLiteral("A file name cannot contain any of the following characters:\n\\ / : * ? \" < > |"));
        m_listView->setFocus();
        return;
    }

    if (isReservedWindowsName(stem)) {
        showNativeMessage(this, QMessageBox::Warning, QStringLiteral("Obscam"),
                          QStringLiteral("The specified file name is reserved by Windows."));
        m_listView->setFocus();
        return;
    }

    const QString newPath = QDir::toNativeSeparators(oldFi.dir().filePath(input));
    QString err;
    if (!platform::renameFileExclusive(oldPath, newPath, &err)) {
        showNativeMessage(this, QMessageBox::Critical, QStringLiteral("Obscam"),
                          err.isEmpty() ? QStringLiteral("Unable to rename file.") : err);
        const QString oldKey = LibraryIndex::canonicalKey(oldPath);
        restoreSelection({oldKey}, oldKey);
        updateInspector();
        updateFooter();
        m_listView->setFocus();
        return;
    }

    if (m_index) {
        m_index->noteRenamed(oldPath, newPath);
    }
    m_listView->setFocus();
}

void LibraryView::deleteSelected()
{
    if (m_modalBusy || m_listView->isEditingNow()) {
        return;
    }
    const QStringList paths = selectedPaths();
    if (paths.isEmpty()) {
        return;
    }

    m_modalBusy = true;
    const auto unlock = qScopeGuard([this]() { m_modalBusy = false; });

    const QString title = paths.size() == 1 ? QStringLiteral("Delete File") : QStringLiteral("Delete Files");
    const QString prompt = paths.size() == 1
                               ? QStringLiteral("Move \"%1\" to the Recycle Bin?").arg(QFileInfo(paths.first()).fileName())
                               : QStringLiteral("Move %1 selected items to the Recycle Bin?").arg(paths.size());
    const auto ans = showNativeMessage(this, QMessageBox::Question, title, prompt,
                                       QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (ans != QMessageBox::Yes) {
        m_listView->setFocus();
        return;
    }

    QStringList deleted;
    QStringList failures;
    for (const QString &path : paths) {
        QString err;
        if (platform::moveFileToRecycleBin(path, &err)) {
            deleted.append(path);
        } else {
            failures.append(QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), err));
        }
    }

    if (!deleted.isEmpty() && m_index) {
        m_index->noteDeleted(deleted);
    }
    if (!failures.isEmpty()) {
        showNativeMessage(this, QMessageBox::Warning, QStringLiteral("Obscam"),
                          QStringLiteral("Some items could not be moved to the Recycle Bin:\n%1").arg(failures.join(QLatin1Char('\n'))));
    }
    m_listView->setFocus();
}

void LibraryView::activateSelected()
{
    const QStringList paths = selectedPaths();
    if (paths.size() == 1) {
        emit playFileRequested(paths.first(), m_kind);
    }
}

void LibraryView::editSelected()
{
    const QStringList paths = selectedPaths();
    if (paths.size() == 1) {
        emit editFileRequested(paths.first(), m_kind);
    }
}

void LibraryView::selectAllItems()
{
    if (m_model->rowCount() > 0) {
        m_listView->selectAll();
    }
}

QStringList LibraryView::selectedPaths() const
{
    QStringList out;
    if (!m_listView || !m_listView->selectionModel()) {
        return out;
    }
    QModelIndexList idxs = m_listView->selectionModel()->selectedIndexes();
    std::sort(idxs.begin(), idxs.end(), [](const QModelIndex &a, const QModelIndex &b) {
        return a.row() < b.row();
    });
    out.reserve(idxs.size());
    for (const QModelIndex &idx : idxs) {
        if (const LibraryEntry *e = m_model->entryAt(idx.row())) {
            out.append(e->filePath);
        }
    }
    return out;
}

QString LibraryView::currentPath() const
{
    if (!m_listView || !m_listView->selectionModel()) {
        return {};
    }
    const QModelIndex idx = m_listView->selectionModel()->currentIndex();
    if (const LibraryEntry *e = m_model->entryAt(idx.row())) {
        return e->filePath;
    }
    return {};
}

} // namespace obscam::ui
