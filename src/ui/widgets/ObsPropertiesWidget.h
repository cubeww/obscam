#pragma once

#include "core/Settings.h"

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <QWidget>

#include <obs.h>

class QFormLayout;
class QLabel;
class QScrollArea;

namespace obscam::ui {

// Dynamic Qt form panel generated from libobs obs_get_encoder_properties().
// Tracks visibility, enabled state, modified callbacks, and defaults, and
// serializes only user-modified overrides back to a QJsonObject.
class ObsPropertiesWidget final : public QWidget {
    Q_OBJECT

public:
    ObsPropertiesWidget(const QString &encoderId,
                        const QJsonObject &savedOverrides,
                        bool seedFromSimple,
                        const VideoCodecProfile &simpleSeed,
                        double fps,
                        QWidget *parent = nullptr);
    ~ObsPropertiesWidget() override;

    ObsPropertiesWidget(const ObsPropertiesWidget &) = delete;
    ObsPropertiesWidget &operator=(const ObsPropertiesWidget &) = delete;

    bool isValid() const { return m_props != nullptr; }
    void commitPendingEdits();
    QJsonObject exportOverrides();
    void resetToDefaults();

private:
    struct RowBinding {
        QByteArray name;
        obs_property_t *prop = nullptr;
        obs_property_type type = OBS_PROPERTY_INVALID;
        QFormLayout *form = nullptr;
        int row = -1;
        QLabel *label = nullptr;
        QWidget *primary = nullptr;
        QWidget *secondary = nullptr; // optional paired QSlider
        bool isInfoText = false;
        bool isMultilineText = false;
        bool isCheckableGroup = false;
    };

    void normalizeListDefaults(obs_properties_t *props);
    void populateForm(obs_properties_t *props, QFormLayout *form, QWidget *parentWidget);
    void syncAllFromObs();
    void syncRowFromObs(const RowBinding &b);
    void triggerModified(obs_property_t *prop);

    QString m_encoderId;
    obs_properties_t *m_props = nullptr;
    obs_data_t *m_settings = nullptr;
    QScrollArea *m_scroll = nullptr;
    QObject *m_wheelFilter = nullptr;
    QVector<RowBinding> m_rows;
    bool m_syncing = false;
};

} // namespace obscam::ui
