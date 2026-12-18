#include "ui/shell/GetStartedView.h"

#include "core/AppState.h"
#include "ui/theme/IconProvider.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSvgRenderer>
#include <QVBoxLayout>
#include <functional>
#include <utility>

namespace obscam::ui {
namespace {

class ArtworkBanner final : public QWidget {
public:
    explicit ArtworkBanner(const QString &svgPath, QWidget *parent = nullptr)
        : QWidget(parent)
        , m_renderer(svgPath, this)
    {
        setFixedHeight(114);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(0, 0, width(), height() + 6), 5.0, 5.0);
        p.setClipPath(clip);
        m_renderer.render(&p, QRectF(0, 0, width(), height()));
    }

private:
    QSvgRenderer m_renderer;
};

class PrimaryModeCard final : public QFrame {
public:
    PrimaryModeCard(const QString &artPath, const QString &title, const QString &tip,
                    std::function<void()> onClick, QWidget *parent = nullptr)
        : QFrame(parent)
        , m_onClick(std::move(onClick))
    {
        setObjectName(QStringLiteral("PrimaryCard"));
        setFixedSize(144, 169);
        setCursor(Qt::PointingHandCursor);
        setToolTip(tip);

        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        layout->addWidget(new ArtworkBanner(artPath, this));

        auto *label = new QLabel(title, this);
        label->setObjectName(QStringLiteral("PrimaryCardTitle"));
        label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        label->setContentsMargins(13, 0, 8, 2);
        label->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        layout->addWidget(label, 1);
    }

protected:
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && rect().contains(event->pos()) && m_onClick) {
            m_onClick();
        }
        QFrame::mouseReleaseEvent(event);
    }

private:
    std::function<void()> m_onClick;
};

} // namespace

GetStartedView::GetStartedView(AppState *state, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(23, 18, 23, 16);
    root->setSpacing(0);

    auto *title = new QLabel(QStringLiteral("Get Started"), this);
    title->setObjectName(QStringLiteral("PageTitle"));
    root->addWidget(title);

    root->addSpacing(4);
    auto *subtitle = new QLabel(QStringLiteral("Select the recording mode you want to use."), this);
    subtitle->setObjectName(QStringLiteral("PageSubtitle"));
    root->addWidget(subtitle);

    root->addSpacing(18);

    // Row 1: 4 illustrated primary cards (144x169, 9px gap -> 603px wide)
    auto *row1 = new QHBoxLayout();
    row1->setSpacing(9);
    row1->addWidget(new PrimaryModeCard(
        QStringLiteral(":/artwork/card-rectangle.svg"),
        QStringLiteral("Rectangle area"),
        QStringLiteral("Record a partial rectangular region on your screen."),
        [this]() { m_state->setModeIfIdle(CaptureMode::Rectangle); },
        this));
    row1->addWidget(new PrimaryModeCard(
        QStringLiteral(":/artwork/card-fullscreen.svg"),
        QStringLiteral("Fullscreen"),
        QStringLiteral("Record the whole screen of a selected display."),
        [this]() { m_state->setModeIfIdle(CaptureMode::Fullscreen); },
        this));
    row1->addWidget(new PrimaryModeCard(
        QStringLiteral(":/artwork/card-window.svg"),
        QStringLiteral("Specific window"),
        QStringLiteral("Record a selected application window."),
        [this]() { m_state->setModeIfIdle(CaptureMode::SpecificWindow); },
        this));
    row1->addWidget(new PrimaryModeCard(
        QStringLiteral(":/artwork/card-game.svg"),
        QStringLiteral("Game recording"),
        QStringLiteral("Record DirectX, OpenGL, or Vulkan games."),
        [this]() { m_state->setModeIfIdle(CaptureMode::Game); },
        this));
    row1->addStretch();
    root->addLayout(row1);

    root->addSpacing(13);

    // Row 2: 4 secondary cards (144x50)
    auto *row2 = new QHBoxLayout();
    row2->setSpacing(9);

    auto makeSecondary = [&](const QString &icon, const QString &text, const QString &tip, auto onClick) {
        auto *btn = new QPushButton(text, this);
        btn->setObjectName(QStringLiteral("SecondaryCard"));
        btn->setFixedSize(144, 50);
        btn->setIcon(makeTintedIcon(icon, {16, 16}, QColor(0x8a, 0xb8, 0xf5)));
        btn->setIconSize({16, 16});
        btn->setCursor(Qt::PointingHandCursor);
        btn->setToolTip(tip);
        connect(btn, &QPushButton::clicked, this, onClick);
        row2->addWidget(btn);
    };

    makeSecondary(QStringLiteral("cam-small"), QStringLiteral(" Device recording"),
                  QStringLiteral("Record external video devices such as a webcam or capture card."),
                  [this]() { m_state->setModeIfIdle(CaptureMode::Device); });
    makeSecondary(QStringLiteral("mode-mouse"), QStringLiteral(" Around mouse"),
                  QStringLiteral("Record a region centered around the moving mouse cursor."),
                  [this]() { m_state->setModeIfIdle(CaptureMode::AroundMouse); });
    makeSecondary(QStringLiteral("mode-audio"), QStringLiteral(" Audio only"),
                  QStringLiteral("Record speaker and microphone audio without video."),
                  [this]() { m_state->setModeIfIdle(CaptureMode::AudioOnly); });
    makeSecondary(QStringLiteral("scissors"), QStringLiteral(" Play && Edit"),
                  QStringLiteral("Open the independent media player and trim editor."),
                  [this]() { emit openPlayerRequested(); });
    row2->addStretch();
    root->addLayout(row2);

    root->addSpacing(26);

    // Bottom quick links row
    auto *links = new QHBoxLayout();
    links->setSpacing(8);
    links->addStretch();

    auto addLink = [&](const QString &text, auto slot, bool addDot) {
        auto *btn = new QPushButton(text, this);
        btn->setObjectName(QStringLiteral("QuickLinkBtn"));
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QPushButton::clicked, this, slot);
        links->addWidget(btn);
        if (addDot) {
            auto *dot = new QLabel(QStringLiteral("·"), this);
            dot->setObjectName(QStringLiteral("QuickLinkDot"));
            links->addWidget(dot);
        }
    };

    addLink(QStringLiteral("Advanced"), &GetStartedView::openAdvancedRequested, true);
    addLink(QStringLiteral("Record Settings"), &GetStartedView::openRecordSettingsRequested, true);
    addLink(QStringLiteral("Format"), &GetStartedView::openFormatSettingsRequested, true);
    addLink(QStringLiteral("Scheduled Recording"), &GetStartedView::openScheduleRequested, false);
    links->addStretch();
    root->addLayout(links);
    root->addStretch();
}

} // namespace obscam::ui
