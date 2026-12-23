#pragma once

#include "cad/StepImport.h"
#include <QDockWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSlider;

namespace rcv {
class ClipPanel final : public QDockWidget {
    Q_OBJECT
public:
    explicit ClipPanel(QWidget* parent);
    void setBounds(const Bounds& bounds);
    void apply();

signals:
    // A negative axis removes the plane.
    void planeChanged(int axis, double position, bool flip);

private:
    Bounds bounds_;
    QComboBox* plane_;
    QDoubleSpinBox* position_;
    QSlider* slider_;
    QCheckBox* flip_;
    QLabel* side_;

    int axis() const;
    void reset();
};
}
