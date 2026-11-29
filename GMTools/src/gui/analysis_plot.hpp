#pragma once

#include "plot_range.hpp"

#include <QPointF>
#include <QWidget>

#include <vector>

class QMouseEvent;
class QWheelEvent;

namespace gmtools::gui {

// One X/Y curve. X must be sorted ascending; the plot downsamples for display
// only, the stored vectors remain the exact analysis result.
struct CurveSeries {
    std::vector<double> x;
    std::vector<double> y;
    QString label;
};

// A reusable 2D curve widget built on plain QPainter. Axis limits, zoom and
// pan are handled by AxisView so every plot shares the same constraints:
// the view can never invert, never shrink below the configured minimum span
// and never leave the complete data range.
class AnalysisPlot final : public QWidget {
    Q_OBJECT
public:
    explicit AnalysisPlot(QWidget* parent = nullptr);

    void set_series(std::vector<CurveSeries> series);
    void set_axis_titles(QString x_title, QString y_title);
    bool set_log_x(bool enabled);
    bool set_log_y(bool enabled);
    bool log_x() const { return x_axis_.logarithmic; }
    bool log_y() const { return y_axis_.logarithmic; }
    void set_empty_text(QString text);
    // Draws a small legend in the plot corner when two or more curves are set.
    void set_show_legend(bool enabled) { show_legend_ = enabled; }
    // Minimum visible spans; call after set_series. Zero keeps the default.
    void set_minimum_spans(double x_span, double y_span);
    void reset_view();
    void reset_x();
    void reset_y();

    QSize minimumSizeHint() const override { return {480, 260}; }

protected:
    void paintEvent(QPaintEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    struct Margin {
        double left{};
        double top{};
        double right{};
        double bottom{};
    };

    Margin compute_margin() const;
    QRectF plot_rect() const;
    double to_pixel_x(double value, const QRectF& rect) const;
    double to_pixel_y(double value, const QRectF& rect) const;
    double from_pixel_x(double pixel, const QRectF& rect) const;
    double from_pixel_y(double pixel, const QRectF& rect) const;
    void update_ranges();
    bool apply_log_range(AxisView& axis, bool enabled, double positive_low, double positive_high,
                         double full_low, double full_high);
    void draw_series(QPainter&, const QRectF& rect);
    void draw_axes(QPainter&, const QRectF& rect);
    void draw_readout(QPainter&, const QRectF& rect);
    void handle_wheel(QWheelEvent*);

    std::vector<CurveSeries> series_;
    std::vector<bool> ordered_;
    double x_full_low_{0.0};
    double x_full_high_{1.0};
    double y_full_low_{0.0};
    double y_full_high_{1.0};
    double x_positive_low_{0.0};
    double x_positive_high_{0.0};
    double y_positive_low_{0.0};
    double y_positive_high_{0.0};
    AxisView x_axis_;
    AxisView y_axis_;
    QString x_title_;
    QString y_title_;
    QString empty_text_;
    bool dragging_{};
    bool drag_both_{};
    QPoint drag_start_;
    QPoint cursor_{-1, -1};
    bool cursor_inside_{};
    bool show_legend_{true};
};

}  // namespace gmtools::gui
