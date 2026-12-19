#include "ui/widgets/ObsPropertiesWidget.h"

#include "obs/EncoderFactory.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QVBoxLayout>
#include <cmath>
#include <limits>

namespace obscam::ui {
namespace {

// Ignore wheel changes on unfocused spin boxes and combo boxes so scrolling
// through the encoder property list does not accidentally mutate settings.
class UnfocusedWheelFilter final : public QObject {
public:
    explicit UnfocusedWheelFilter(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    bool eventFilter(QObject *obj, QEvent *ev) override
    {
        if (ev->type() == QEvent::Wheel) {
            if (auto *w = qobject_cast<QWidget *>(obj); w && !w->hasFocus()) {
                ev->ignore();
                return true;
            }
        }
        return QObject::eventFilter(obj, ev);
    }
};

int decimalsForStep(double step)
{
    if (step <= 0.0 || !std::isfinite(step)) {
        return 2;
    }
    int d = 0;
    double scaled = step;
    while (d < 4 && std::abs(scaled - std::round(scaled)) > 1e-6) {
        scaled *= 10.0;
        ++d;
    }
    return d;
}

int findStringComboIndex(const QComboBox *combo, const QString &val)
{
    int idx = combo->findData(val, Qt::UserRole, Qt::MatchExactly);
    if (idx < 0) {
        idx = combo->findData(val, Qt::UserRole, Qt::MatchFixedString);
    }
    return idx;
}

bool comboItemsDiffer(const QComboBox *combo, obs_property_t *prop, obs_combo_format fmt)
{
    const size_t count = obs_property_list_item_count(prop);
    if (static_cast<size_t>(combo->count()) != count) {
        return true;
    }
    const auto *model = qobject_cast<const QStandardItemModel *>(combo->model());
    for (size_t i = 0; i < count; ++i) {
        const int ii = static_cast<int>(i);
        const char *rawName = obs_property_list_item_name(prop, i);
        const QString name = rawName ? QString::fromUtf8(rawName) : QString();
        if (combo->itemText(ii) != name) {
            return true;
        }
        const bool disabled = obs_property_list_item_disabled(prop, i);
        if (model && model->item(ii) && model->item(ii)->isEnabled() == disabled) {
            return true;
        }
        const QVariant curData = combo->itemData(ii);
        if (fmt == OBS_COMBO_FORMAT_STRING) {
            const char *s = obs_property_list_item_string(prop, i);
            if (curData.toString() != (s ? QString::fromUtf8(s) : QString())) {
                return true;
            }
        } else if (fmt == OBS_COMBO_FORMAT_INT) {
            if (curData.toLongLong() != obs_property_list_item_int(prop, i)) {
                return true;
            }
        } else if (fmt == OBS_COMBO_FORMAT_FLOAT) {
            if (std::abs(curData.toDouble() - obs_property_list_item_float(prop, i)) > 1e-9) {
                return true;
            }
        } else if (fmt == OBS_COMBO_FORMAT_BOOL) {
            if (curData.toBool() != obs_property_list_item_bool(prop, i)) {
                return true;
            }
        }
    }
    return false;
}

void populateComboItems(QComboBox *combo, obs_property_t *prop, obs_combo_format fmt)
{
    combo->clear();
    auto *model = qobject_cast<QStandardItemModel *>(combo->model());
    const size_t count = obs_property_list_item_count(prop);
    for (size_t i = 0; i < count; ++i) {
        const char *rawName = obs_property_list_item_name(prop, i);
        const QString name = rawName ? QString::fromUtf8(rawName) : QString();
        if (fmt == OBS_COMBO_FORMAT_STRING) {
            const char *s = obs_property_list_item_string(prop, i);
            combo->addItem(name, s ? QString::fromUtf8(s) : QString());
        } else if (fmt == OBS_COMBO_FORMAT_INT) {
            combo->addItem(name, QVariant::fromValue<qlonglong>(obs_property_list_item_int(prop, i)));
        } else if (fmt == OBS_COMBO_FORMAT_FLOAT) {
            combo->addItem(name, obs_property_list_item_float(prop, i));
        } else if (fmt == OBS_COMBO_FORMAT_BOOL) {
            combo->addItem(name, obs_property_list_item_bool(prop, i));
        }
        if (obs_property_list_item_disabled(prop, i) && model) {
            if (QStandardItem *item = model->item(combo->count() - 1)) {
                item->setEnabled(false);
            }
        }
    }
}

void applyTooltip(QWidget *w, const QString &tip)
{
    if (w && !tip.isEmpty()) {
        w->setToolTip(tip);
    }
}

QFormLayout *makePropertyForm(QWidget *parent)
{
    auto *form = new QFormLayout(parent);
    form->setContentsMargins(6, 6, 10, 6);
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(7);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::DontWrapRows);
    return form;
}

} // namespace

ObsPropertiesWidget::ObsPropertiesWidget(const QString &encoderId,
                                         const QJsonObject &savedOverrides,
                                         bool seedFromSimple,
                                         const VideoCodecProfile &simpleSeed,
                                         double fps,
                                         QWidget *parent)
    : QWidget(parent)
    , m_encoderId(encoderId)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_wheelFilter = new UnfocusedWheelFilter(this);

    const QByteArray encUtf8 = m_encoderId.toUtf8();
    if (obs_initialized() && !encUtf8.isEmpty()) {
        m_props = obs_get_encoder_properties(encUtf8.constData());
        m_settings = obs_encoder_defaults(encUtf8.constData());
    }
    if (!m_settings && obs_initialized()) {
        m_settings = obs_data_create();
    }

    if (!m_props || !m_settings) {
        auto *empty = new QLabel(tr("Native OBS properties are unavailable for this encoder."), this);
        empty->setWordWrap(true);
        empty->setAlignment(Qt::AlignCenter);
        empty->setStyleSheet(QStringLiteral("color: #64748b; padding: 16px;"));
        root->addWidget(empty);
        return;
    }

    if (seedFromSimple) {
        const double safeFps = (fps > 0.0) ? fps : 30.0;
        const int keyintSec = qMax(1, qRound(static_cast<double>(qMax(1, simpleSeed.keyframeInterval)) / safeFps));
        EncoderFactory::populateSimpleEncoderSettings(m_encoderId, simpleSeed, keyintSec, m_settings);
    } else {
        EncoderFactory::applyObsSettingsObject(m_encoderId, savedOverrides, m_settings);
    }
    normalizeListDefaults(m_props);
    obs_properties_apply_settings(m_props, m_settings);

    m_scroll = new QScrollArea(this);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *container = new QWidget(m_scroll);
    auto *form = makePropertyForm(container);
    populateForm(m_props, form, container);
    m_scroll->setWidget(container);
    root->addWidget(m_scroll);

    syncAllFromObs();
}

ObsPropertiesWidget::~ObsPropertiesWidget()
{
    if (m_props) {
        obs_properties_destroy(m_props);
        m_props = nullptr;
    }
    if (m_settings) {
        obs_data_release(m_settings);
        m_settings = nullptr;
    }
}

void ObsPropertiesWidget::normalizeListDefaults(obs_properties_t *props)
{
    for (obs_property_t *p = obs_properties_first(props); p != nullptr; obs_property_next(&p)) {
        const obs_property_type type = obs_property_get_type(p);
        if (type == OBS_PROPERTY_GROUP) {
            if (obs_properties_t *sub = obs_property_group_content(p)) {
                normalizeListDefaults(sub);
            }
            continue;
        }
        if (type != OBS_PROPERTY_LIST || obs_property_list_format(p) != OBS_COMBO_FORMAT_STRING) {
            continue;
        }
        const char *name = obs_property_name(p);
        if (!name || !*name) {
            continue;
        }
        const char *curRaw = obs_data_get_string(m_settings, name);
        const QString cur = curRaw ? QString::fromUtf8(curRaw) : QString();
        bool exact = false;
        QString ciMatch;
        const size_t count = obs_property_list_item_count(p);
        for (size_t i = 0; i < count; ++i) {
            const char *itemRaw = obs_property_list_item_string(p, i);
            const QString item = itemRaw ? QString::fromUtf8(itemRaw) : QString();
            if (item == cur) {
                exact = true;
                break;
            }
            if (ciMatch.isNull() && item.compare(cur, Qt::CaseInsensitive) == 0) {
                ciMatch = item;
            }
        }
        if (!exact && !ciMatch.isNull()) {
            const QByteArray utf8 = ciMatch.toUtf8();
            obs_data_set_string(m_settings, name, utf8.constData());
        }
    }
}

void ObsPropertiesWidget::populateForm(obs_properties_t *props, QFormLayout *form, QWidget *parentWidget)
{
    for (obs_property_t *p = obs_properties_first(props); p != nullptr; obs_property_next(&p)) {
        const char *rawName = obs_property_name(p);
        if (!rawName || !*rawName) {
            continue;
        }
        const QByteArray name(rawName);
        const char *rawDesc = obs_property_description(p);
        const QString desc = rawDesc ? QString::fromUtf8(rawDesc) : QString::fromUtf8(name);
        const char *rawLong = obs_property_long_description(p);
        const QString tip = rawLong ? QString::fromUtf8(rawLong) : QString();
        const obs_property_type type = obs_property_get_type(p);

        RowBinding binding;
        binding.name = name;
        binding.prop = p;
        binding.type = type;
        binding.form = form;

        if (type == OBS_PROPERTY_BOOL) {
            auto *cb = new QCheckBox(desc, parentWidget);
            cb->setAccessibleName(desc);
            applyTooltip(cb, tip);
            connect(cb, &QCheckBox::toggled, this, [this, p, name](bool checked) {
                if (m_syncing || !m_settings) return;
                obs_data_set_bool(m_settings, name.constData(), checked);
                triggerModified(p);
            });
            form->addRow(QString(), cb);
            binding.row = form->rowCount() - 1;
            binding.primary = cb;
        } else if (type == OBS_PROPERTY_INT) {
            const int minV = obs_property_int_min(p);
            const int maxV = obs_property_int_max(p);
            const int stepV = qMax(1, obs_property_int_step(p));
            const char *suf = obs_property_int_suffix(p);

            auto *lbl = new QLabel(desc, parentWidget);
            applyTooltip(lbl, tip);

            auto *spin = new QSpinBox(parentWidget);
            spin->setRange(minV, qMax(minV, maxV));
            spin->setSingleStep(stepV);
            spin->setFocusPolicy(Qt::StrongFocus);
            spin->installEventFilter(m_wheelFilter);
            spin->setAccessibleName(desc);
            if (obs_property_int_type(p) != OBS_NUMBER_SLIDER) {
                spin->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            }
            if (suf && *suf) {
                spin->setSuffix(QString::fromUtf8(suf));
            }
            applyTooltip(spin, tip);

            QSlider *slider = nullptr;
            QWidget *field = spin;
            if (obs_property_int_type(p) == OBS_NUMBER_SLIDER) {
                auto *wrap = new QWidget(parentWidget);
                auto *hl = new QHBoxLayout(wrap);
                hl->setContentsMargins(0, 0, 0, 0);
                hl->setSpacing(8);
                slider = new QSlider(Qt::Horizontal, wrap);
                slider->setRange(minV, qMax(minV, maxV));
                slider->setSingleStep(stepV);
                slider->setFocusPolicy(Qt::StrongFocus);
                slider->installEventFilter(m_wheelFilter);
                applyTooltip(slider, tip);
                hl->addWidget(slider, 1);
                hl->addWidget(spin);
                field = wrap;

                connect(slider, &QSlider::valueChanged, this, [this, p, name, spin](int val) {
                    if (m_syncing || !m_settings) return;
                    m_syncing = true;
                    spin->setValue(val);
                    m_syncing = false;
                    obs_data_set_int(m_settings, name.constData(), val);
                    triggerModified(p);
                });
            }

            connect(spin, qOverload<int>(&QSpinBox::valueChanged), this, [this, p, name, slider](int val) {
                if (m_syncing || !m_settings) return;
                if (slider) {
                    m_syncing = true;
                    slider->setValue(val);
                    m_syncing = false;
                }
                obs_data_set_int(m_settings, name.constData(), val);
                triggerModified(p);
            });

            form->addRow(lbl, field);
            binding.row = form->rowCount() - 1;
            binding.label = lbl;
            binding.primary = spin;
            binding.secondary = slider;
        } else if (type == OBS_PROPERTY_FLOAT) {
            const double minV = obs_property_float_min(p);
            const double maxV = qMax(minV, obs_property_float_max(p));
            const double stepV = obs_property_float_step(p);
            const double safeStep = (stepV > 0.0 && std::isfinite(stepV)) ? stepV : 0.1;
            const char *suf = obs_property_float_suffix(p);

            auto *lbl = new QLabel(desc, parentWidget);
            applyTooltip(lbl, tip);

            auto *spin = new QDoubleSpinBox(parentWidget);
            spin->setRange(minV, maxV);
            spin->setSingleStep(safeStep);
            spin->setDecimals(decimalsForStep(safeStep));
            spin->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            spin->setFocusPolicy(Qt::StrongFocus);
            spin->installEventFilter(m_wheelFilter);
            spin->setAccessibleName(desc);
            if (suf && *suf) {
                spin->setSuffix(QString::fromUtf8(suf));
            }
            applyTooltip(spin, tip);

            connect(spin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, p, name](double val) {
                if (m_syncing || !m_settings) return;
                obs_data_set_double(m_settings, name.constData(), val);
                triggerModified(p);
            });

            form->addRow(lbl, spin);
            binding.row = form->rowCount() - 1;
            binding.label = lbl;
            binding.primary = spin;
        } else if (type == OBS_PROPERTY_LIST) {
            const obs_combo_format fmt = obs_property_list_format(p);
            const bool editable = (obs_property_list_type(p) == OBS_COMBO_TYPE_EDITABLE);

            auto *lbl = new QLabel(desc, parentWidget);
            applyTooltip(lbl, tip);

            auto *combo = new QComboBox(parentWidget);
            combo->setEditable(editable);
            combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            combo->setMinimumContentsLength(16);
            combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            combo->setFocusPolicy(Qt::StrongFocus);
            combo->installEventFilter(m_wheelFilter);
            combo->setAccessibleName(desc);
            applyTooltip(combo, tip);
            populateComboItems(combo, p, fmt);

            if (editable && fmt == OBS_COMBO_FORMAT_STRING) {
                connect(combo, &QComboBox::currentTextChanged, this, [this, p, name](const QString &txt) {
                    if (m_syncing || !m_settings) return;
                    const QByteArray utf8 = txt.toUtf8();
                    obs_data_set_string(m_settings, name.constData(), utf8.constData());
                    triggerModified(p);
                });
            } else {
                connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this,
                        [this, p, name, combo, fmt](int idx) {
                            if (m_syncing || !m_settings || idx < 0) return;
                            const QVariant data = combo->itemData(idx);
                            if (fmt == OBS_COMBO_FORMAT_STRING) {
                                const QByteArray utf8 = data.toString().toUtf8();
                                obs_data_set_string(m_settings, name.constData(), utf8.constData());
                            } else if (fmt == OBS_COMBO_FORMAT_INT) {
                                obs_data_set_int(m_settings, name.constData(), data.toLongLong());
                            } else if (fmt == OBS_COMBO_FORMAT_FLOAT) {
                                obs_data_set_double(m_settings, name.constData(), data.toDouble());
                            } else if (fmt == OBS_COMBO_FORMAT_BOOL) {
                                obs_data_set_bool(m_settings, name.constData(), data.toBool());
                            }
                            triggerModified(p);
                        });
            }

            form->addRow(lbl, combo);
            binding.row = form->rowCount() - 1;
            binding.label = lbl;
            binding.primary = combo;
        } else if (type == OBS_PROPERTY_TEXT) {
            const obs_text_type textType = obs_property_text_type(p);
            if (textType == OBS_TEXT_INFO) {
                auto *info = new QLabel(desc, parentWidget);
                info->setWordWrap(obs_property_text_info_word_wrap(p));
                const obs_text_info_type infoType = obs_property_text_info_type(p);
                if (infoType == OBS_TEXT_INFO_WARNING) {
                    info->setStyleSheet(QStringLiteral("color: #92400e; background: #fef3c7; padding: 6px; border-radius: 3px;"));
                } else if (infoType == OBS_TEXT_INFO_ERROR) {
                    info->setStyleSheet(QStringLiteral("color: #991b1b; background: #fee2e2; padding: 6px; border-radius: 3px;"));
                } else {
                    info->setStyleSheet(QStringLiteral("color: #475569; padding: 2px 0;"));
                }
                applyTooltip(info, tip);
                form->addRow(info);
                binding.row = form->rowCount() - 1;
                binding.primary = info;
                binding.isInfoText = true;
            } else if (textType == OBS_TEXT_MULTILINE) {
                auto *lbl = new QLabel(desc, parentWidget);
                applyTooltip(lbl, tip);
                auto *edit = new QPlainTextEdit(parentWidget);
                edit->setFixedHeight(64);
                edit->setAccessibleName(desc);
                applyTooltip(edit, tip);
                connect(edit, &QPlainTextEdit::textChanged, this, [this, p, name, edit]() {
                    if (m_syncing || !m_settings) return;
                    const QByteArray utf8 = edit->toPlainText().toUtf8();
                    obs_data_set_string(m_settings, name.constData(), utf8.constData());
                    triggerModified(p);
                });
                form->addRow(lbl, edit);
                binding.row = form->rowCount() - 1;
                binding.label = lbl;
                binding.primary = edit;
                binding.isMultilineText = true;
            } else {
                auto *lbl = new QLabel(desc, parentWidget);
                applyTooltip(lbl, tip);
                auto *edit = new QLineEdit(parentWidget);
                if (textType == OBS_TEXT_PASSWORD) {
                    edit->setEchoMode(QLineEdit::Password);
                }
                edit->setAccessibleName(desc);
                applyTooltip(edit, tip);
                connect(edit, &QLineEdit::textChanged, this, [this, p, name](const QString &txt) {
                    if (m_syncing || !m_settings) return;
                    const QByteArray utf8 = txt.toUtf8();
                    obs_data_set_string(m_settings, name.constData(), utf8.constData());
                    triggerModified(p);
                });
                form->addRow(lbl, edit);
                binding.row = form->rowCount() - 1;
                binding.label = lbl;
                binding.primary = edit;
            }
        } else if (type == OBS_PROPERTY_GROUP) {
            auto *box = new QGroupBox(desc, parentWidget);
            const bool checkable = (obs_property_group_type(p) == OBS_GROUP_CHECKABLE);
            box->setCheckable(checkable);
            applyTooltip(box, tip);
            auto *subForm = makePropertyForm(box);
            if (checkable) {
                connect(box, &QGroupBox::toggled, this, [this, p, name](bool checked) {
                    if (m_syncing || !m_settings) return;
                    obs_data_set_bool(m_settings, name.constData(), checked);
                    triggerModified(p);
                });
            }
            if (obs_properties_t *sub = obs_property_group_content(p)) {
                populateForm(sub, subForm, box);
            }
            form->addRow(box);
            binding.row = form->rowCount() - 1;
            binding.primary = box;
            binding.isCheckableGroup = checkable;
        } else {
            continue;
        }

        m_rows.push_back(binding);
    }
}

void ObsPropertiesWidget::syncAllFromObs()
{
    if (!m_props || !m_settings) {
        return;
    }
    const bool prev = m_syncing;
    m_syncing = true;
    for (const RowBinding &b : m_rows) {
        syncRowFromObs(b);
    }
    m_syncing = prev;
}

void ObsPropertiesWidget::syncRowFromObs(const RowBinding &b)
{
    if (!b.prop || !b.form || b.row < 0) {
        return;
    }
    const bool visible = obs_property_visible(b.prop);
    const bool enabled = obs_property_enabled(b.prop);
    b.form->setRowVisible(b.row, visible);
    if (b.label) {
        b.label->setEnabled(enabled);
    }
    if (b.primary) {
        b.primary->setEnabled(enabled);
    }
    if (b.secondary) {
        b.secondary->setEnabled(enabled);
    }

    if (b.type == OBS_PROPERTY_BOOL) {
        if (auto *cb = qobject_cast<QCheckBox *>(b.primary)) {
            cb->setChecked(obs_data_get_bool(m_settings, b.name.constData()));
        }
    } else if (b.type == OBS_PROPERTY_INT) {
        if (auto *spin = qobject_cast<QSpinBox *>(b.primary)) {
            const int minV = obs_property_int_min(b.prop);
            const int maxV = qMax(minV, obs_property_int_max(b.prop));
            spin->setRange(minV, maxV);
            const long long raw = obs_data_get_int(m_settings, b.name.constData());
            const int clamped = static_cast<int>(
                qBound<long long>(static_cast<long long>(std::numeric_limits<int>::min()),
                                  raw,
                                  static_cast<long long>(std::numeric_limits<int>::max())));
            spin->setValue(clamped);
            if (auto *slider = qobject_cast<QSlider *>(b.secondary)) {
                slider->setRange(minV, maxV);
                slider->setValue(spin->value());
            }
        }
    } else if (b.type == OBS_PROPERTY_FLOAT) {
        if (auto *spin = qobject_cast<QDoubleSpinBox *>(b.primary)) {
            const double minV = obs_property_float_min(b.prop);
            const double maxV = qMax(minV, obs_property_float_max(b.prop));
            spin->setRange(minV, maxV);
            spin->setValue(obs_data_get_double(m_settings, b.name.constData()));
        }
    } else if (b.type == OBS_PROPERTY_LIST) {
        if (auto *combo = qobject_cast<QComboBox *>(b.primary)) {
            const obs_combo_format fmt = obs_property_list_format(b.prop);
            if (comboItemsDiffer(combo, b.prop, fmt)) {
                populateComboItems(combo, b.prop, fmt);
            }
            if (fmt == OBS_COMBO_FORMAT_STRING) {
                const char *raw = obs_data_get_string(m_settings, b.name.constData());
                const QString val = raw ? QString::fromUtf8(raw) : QString();
                if (combo->isEditable()) {
                    if (combo->currentText() != val) {
                        combo->setCurrentText(val);
                    }
                } else {
                    const int idx = findStringComboIndex(combo, val);
                    if (idx >= 0) {
                        combo->setCurrentIndex(idx);
                    }
                }
            } else if (fmt == OBS_COMBO_FORMAT_INT) {
                const qlonglong val = obs_data_get_int(m_settings, b.name.constData());
                const int idx = combo->findData(QVariant::fromValue<qlonglong>(val));
                if (idx >= 0) {
                    combo->setCurrentIndex(idx);
                }
            } else if (fmt == OBS_COMBO_FORMAT_FLOAT) {
                const double val = obs_data_get_double(m_settings, b.name.constData());
                for (int i = 0; i < combo->count(); ++i) {
                    if (std::abs(combo->itemData(i).toDouble() - val) <= 1e-9) {
                        combo->setCurrentIndex(i);
                        break;
                    }
                }
            } else if (fmt == OBS_COMBO_FORMAT_BOOL) {
                const int idx = combo->findData(obs_data_get_bool(m_settings, b.name.constData()));
                if (idx >= 0) {
                    combo->setCurrentIndex(idx);
                }
            }
        }
    } else if (b.type == OBS_PROPERTY_TEXT) {
        if (b.isInfoText) {
            if (auto *lbl = qobject_cast<QLabel *>(b.primary)) {
                const char *rawDesc = obs_property_description(b.prop);
                lbl->setText(rawDesc ? QString::fromUtf8(rawDesc) : QString());
            }
        } else if (b.isMultilineText) {
            if (auto *edit = qobject_cast<QPlainTextEdit *>(b.primary)) {
                const char *raw = obs_data_get_string(m_settings, b.name.constData());
                const QString val = raw ? QString::fromUtf8(raw) : QString();
                if (edit->toPlainText() != val) {
                    edit->setPlainText(val);
                }
            }
        } else if (auto *edit = qobject_cast<QLineEdit *>(b.primary)) {
            const char *raw = obs_data_get_string(m_settings, b.name.constData());
            const QString val = raw ? QString::fromUtf8(raw) : QString();
            if (edit->text() != val) {
                edit->setText(val);
            }
        }
    } else if (b.type == OBS_PROPERTY_GROUP && b.isCheckableGroup) {
        if (auto *box = qobject_cast<QGroupBox *>(b.primary)) {
            box->setChecked(obs_data_get_bool(m_settings, b.name.constData()));
        }
    }
}

void ObsPropertiesWidget::triggerModified(obs_property_t *prop)
{
    if (!prop || !m_settings) {
        return;
    }
    if (obs_property_modified(prop, m_settings)) {
        syncAllFromObs();
    }
}

void ObsPropertiesWidget::commitPendingEdits()
{
    for (const RowBinding &b : m_rows) {
        if (auto *spin = qobject_cast<QSpinBox *>(b.primary)) {
            spin->interpretText();
        } else if (auto *dspin = qobject_cast<QDoubleSpinBox *>(b.primary)) {
            dspin->interpretText();
        }
    }
}

QJsonObject ObsPropertiesWidget::exportOverrides()
{
    if (!m_settings) {
        return {};
    }
    commitPendingEdits();
    const char *json = obs_data_get_json(m_settings);
    if (!json || !*json) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(QByteArray(json));
    return doc.isObject() ? doc.object() : QJsonObject{};
}

void ObsPropertiesWidget::resetToDefaults()
{
    if (!m_props || !obs_initialized()) {
        return;
    }
    if (m_settings) {
        obs_data_release(m_settings);
        m_settings = nullptr;
    }
    m_settings = obs_encoder_defaults(m_encoderId.toUtf8().constData());
    if (!m_settings) {
        m_settings = obs_data_create();
    }
    normalizeListDefaults(m_props);
    obs_properties_apply_settings(m_props, m_settings);
    syncAllFromObs();
}

} // namespace obscam::ui
