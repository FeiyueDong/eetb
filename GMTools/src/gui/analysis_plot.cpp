#include "analysis_plot.hpp"

#include "plot_points.hpp"

#include <QFontMetricsF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QResizeEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>

namespace gmtools::gui {
namespace {

struct Tick {
    double value{};
    QString label;
};

double nice_step(double span, int target) {
    if (!(span > 0.0) || !std::isfinite(span) || target <= 0)
        return 1.0;
    const double raw = span / static_cast<double>(target);
    const double exponent = std::floor(std::log10(raw));
    const double base = std::pow(10.0, exponent);
    const double fraction = raw / base;
    double multiplier = 10.0;
    if (fraction <= 1.0)
        multiplier = 1.0;
    else if (fraction <= 2.0)
        multiplier = 2.0;
    else if (fraction <= 2.5)
        multiplier = 2.5;
    else if (fraction <= 5.0)
        multiplier = 5.0;
    return multiplier * base;
}

bool wants_scientific(double magnitude, double step) {
    return (magnitude >= 1e5) || (magnitude > 0.0 && magnitude < 1e-3) || (step > 0.0 && step < 1e-4);
}

QString format_value(double value, double step, bool scientific = false) {
    if (!std::isfinite(value))
        return {};
    QString text;
    const bool simple_step = step > 0.0 && std::isfinite(step) && !scientific;
    if (simple_step) {
        const int decimals = std::clamp(static_cast<int>(std::ceil(-std::log10(step) + 0.35)), 0, 6);
        const double magnitude = std::abs(value);
        if (magnitude != 0.0 && (magnitude >= 1e5 || magnitude < std::pow(10.0, -decimals)))
            text = QString::number(value, 'g', 4);
        else if (decimals == 0)
            text = QString::number(std::round(value));
        else
            text = QString::number(value, 'f', decimals);
    } else {
        text = QString::number(value, 'g', 6);
    }
    if (text.startsWith(QLatin1Char('-'))) {
        bool only_zeroes = true;
        for (int i = 1; i < text.size(); ++i)
            if (text[i] != QLatin1Char('0') && text[i] != QLatin1Char('.'))
                only_zeroes = false;
        if (only_zeroes)
            text.remove(0, 1);  // never show "-0"
    }
    return text;
}

std::vector<Tick> linear_ticks(double lower, double upper, double step, bool scientific = false) {
    std::vector<Tick> ticks;
    if (!(upper > lower) || !(step > 0.0) || !std::isfinite(step))
        return ticks;
    const double start = std::ceil(lower / step - 1e-9) * step;
    for (int index = 0; index < 400; ++index) {
        const double value = start + static_cast<double>(index) * step;
        if (value > upper + step * 1e-9)
            break;
        if (value >= lower - step * 1e-9)
            ticks.push_back({value, format_value(value, step, scientific)});
    }
    return ticks;
}

std::vector<Tick> logarithmic_ticks(double lower, double upper) {
    std::vector<Tick> ticks;
    if (!(lower > 0.0) || !(upper > lower))
        return ticks;
    const int first = static_cast<int>(std::floor(std::log10(lower)));
    const int last = static_cast<int>(std::ceil(std::log10(upper)));
    for (int exponent = first; exponent <= last && exponent - first < 48; ++exponent) {
        const double base = std::pow(10.0, exponent);
        for (const int multiple : {1, 2, 5}) {
            const double value = base * static_cast<double>(multiple);
            if (value < lower || value > upper)
                continue;
            ticks.push_back({value, QString::number(value, 'g', 6)});
        }
    }
    return ticks;
}

QColor series_colour(const QPalette& palette, std::size_t index) {
    switch (index) {
    case 0:
        return palette.color(QPalette::Highlight).darker(115);
    case 1:
        return QColor(0xd8, 0x6b, 0x00);
    case 2:
        return QColor(0x2e, 0x7d, 0x32);
    case 3:
        return QColor(0xb0, 0x3a, 0x2e);
    default:
        return QColor::fromHsvF(static_cast<float>((index * 0.37) - std::floor(index * 0.37)), 0.55f, 0.62f);
    }
}

}  // namespace

AnalysisPlot::AnalysisPlot(QWidget* parent) : QWidget(parent) {
    setMinimumSize(360, 200);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    x_axis_.set_full(0.0, 1.0);
    y_axis_.set_full(0.0, 1.0);
}

void AnalysisPlot::set_series(std::vector<CurveSeries> series) {
    series_.clear();
    series_.reserve(series.size());
    const QPalette pal = palette();
    for (std::size_t index = 0; index < series.size(); ++index) {
        SeriesState state;
        state.ordered = monotonic_x(series[index].x);
        state.colour = series_colour(pal, index);
        state.data = std::move(series[index]);
        series_.push_back(std::move(state));
    }
    points_cache_.assign(series_.size(), DisplayCache{});
    update_ranges();
    invalidate_layer();
    update();
}

bool AnalysisPlot::series_visible(std::size_t index) const {
    return index < series_.size() && series_[index].visible;
}

void AnalysisPlot::set_series_visible(std::size_t index, bool visible) {
    if (index >= series_.size() || series_[index].visible == visible)
        return;
    series_[index].visible = visible;
    update_y_range_from_visible();
    apply_log_range(y_axis_, y_axis_.logarithmic, y_positive_low_, y_positive_high_, y_full_low_, y_full_high_);
    invalidate_layer();
    update();
}

bool AnalysisPlot::all_series_hidden() const {
    if (series_.empty())
        return false;
    return std::none_of(series_.begin(), series_.end(), [](const SeriesState& state) { return state.visible; });
}

void AnalysisPlot::set_axis_titles(QString x_title, QString y_title) {
    x_title_ = std::move(x_title);
    y_title_ = std::move(y_title);
    invalidate_layer();
    update();
}

void AnalysisPlot::set_empty_text(QString text) {
    empty_text_ = std::move(text);
    update();
}

void AnalysisPlot::set_show_legend(bool enabled) {
    if (show_legend_ == enabled)
        return;
    show_legend_ = enabled;
    invalidate_layer();
    update();
}

void AnalysisPlot::set_minimum_spans(double x_span, double y_span) {
    if (x_span > 0.0)
        x_axis_.min_span = x_span;
    if (y_span > 0.0)
        y_axis_.min_span = y_span;
    invalidate_layer();
    update();
}

bool AnalysisPlot::set_log_x(bool enabled) {
    const bool applied =
        apply_log_range(x_axis_, enabled, x_positive_low_, x_positive_high_, x_full_low_, x_full_high_);
    invalidate_layer();
    update();
    return applied;
}

bool AnalysisPlot::set_log_y(bool enabled) {
    const bool applied =
        apply_log_range(y_axis_, enabled, y_positive_low_, y_positive_high_, y_full_low_, y_full_high_);
    invalidate_layer();
    update();
    return applied;
}

// A logarithmic axis can only show positive coordinates, so its complete range
// is built from the finite positive samples alone. Zero stays in the exported
// data and in the linear view; when no positive coordinate exists the request is
// refused and the axis keeps its linear range instead of inventing a small
// positive placeholder.
bool AnalysisPlot::apply_log_range(AxisView& axis, bool enabled, double positive_low, double positive_high,
                                   double full_low, double full_high) {
    const bool usable = positive_high > positive_low && positive_low > 0.0 && std::isfinite(positive_low) &&
                        std::isfinite(positive_high);
    if (enabled && !usable) {
        axis.set_logarithmic(false);
        axis.set_full(full_low, full_high);
        return false;
    }
    if (enabled) {
        // Switch to linear before replacing the complete range so the axis does
        // not carry a stale logarithmic range into set_full().
        axis.set_logarithmic(false);
        axis.set_full(positive_low, positive_high);
        axis.set_logarithmic(true);
        return true;
    }
    axis.set_logarithmic(false);
    axis.set_full(full_low, full_high);
    return true;
}

void AnalysisPlot::reset_view() {
    x_axis_.reset();
    y_axis_.reset();
    invalidate_layer();
    update();
}

void AnalysisPlot::reset_x() {
    x_axis_.reset();
    invalidate_layer();
    update();
}

void AnalysisPlot::reset_y() {
    y_axis_.reset();
    invalidate_layer();
    update();
}

void AnalysisPlot::update_ranges() {
    double x_low = std::numeric_limits<double>::infinity();
    double x_high = -std::numeric_limits<double>::infinity();
    for (const SeriesState& state : series_) {
        const std::size_t count = std::min(state.data.x.size(), state.data.y.size());
        for (std::size_t i = 0; i < count; ++i) {
            if (!std::isfinite(state.data.x[i]) || !std::isfinite(state.data.y[i]))
                continue;
            x_low = std::min(x_low, state.data.x[i]);
            x_high = std::max(x_high, state.data.x[i]);
        }
    }
    if (!(x_high > x_low)) {
        x_low = 0.0;
        x_high = 1.0;
    }
    x_full_low_ = x_low;
    x_full_high_ = x_high;
    x_axis_.set_full(x_full_low_, x_full_high_);

    // The abscissa complete range covers every curve, while the ordinate range
    // follows the visible subset only.
    double positive_low = std::numeric_limits<double>::infinity();
    double positive_high = -std::numeric_limits<double>::infinity();
    for (const SeriesState& state : series_) {
        if (!state.visible)
            continue;
        const std::size_t count = std::min(state.data.x.size(), state.data.y.size());
        for (std::size_t i = 0; i < count; ++i) {
            if (state.data.x[i] <= 0.0 || !std::isfinite(state.data.x[i]))
                continue;
            positive_low = std::min(positive_low, state.data.x[i]);
            positive_high = std::max(positive_high, state.data.x[i]);
        }
    }
    x_positive_low_ = positive_high > positive_low ? positive_low : 0.0;
    x_positive_high_ = positive_high > positive_low ? positive_high : 0.0;
    update_y_range_from_visible();
    apply_log_range(x_axis_, x_axis_.logarithmic, x_positive_low_, x_positive_high_, x_full_low_, x_full_high_);
    apply_log_range(y_axis_, y_axis_.logarithmic, y_positive_low_, y_positive_high_, y_full_low_, y_full_high_);
}

void AnalysisPlot::update_y_range_from_visible() {
    double y_low = std::numeric_limits<double>::infinity();
    double y_high = -std::numeric_limits<double>::infinity();
    double positive_low = std::numeric_limits<double>::infinity();
    double positive_high = -std::numeric_limits<double>::infinity();
    for (const SeriesState& state : series_) {
        if (!state.visible)
            continue;
        const std::size_t count = std::min(state.data.x.size(), state.data.y.size());
        for (std::size_t i = 0; i < count; ++i) {
            if (!std::isfinite(state.data.x[i]) || !std::isfinite(state.data.y[i]))
                continue;
            y_low = std::min(y_low, state.data.y[i]);
            y_high = std::max(y_high, state.data.y[i]);
            if (state.data.y[i] > 0.0) {
                positive_low = std::min(positive_low, state.data.y[i]);
                positive_high = std::max(positive_high, state.data.y[i]);
            }
        }
    }
    if (!(y_high > y_low)) {
        const double centre = std::isfinite(y_low) ? y_low : 0.0;
        const double pad = std::max(std::abs(centre), 1.0) * 0.05;
        y_low = centre - pad;
        y_high = centre + pad;
    }
    y_full_low_ = y_low;
    y_full_high_ = y_high;
    y_positive_low_ = positive_high > positive_low ? positive_low : 0.0;
    y_positive_high_ = positive_high > positive_low ? positive_high : 0.0;
    if (!all_series_hidden())
        y_axis_.set_full(y_full_low_, y_full_high_);
    else
        y_axis_.set_full(0.0, 1.0);
}

AnalysisPlot::Margin AnalysisPlot::compute_margin() const {
    const QFontMetricsF metrics(font());
    Margin margin;
    margin.top = 10.0 + metrics.height() * 0.5;
    margin.right = 16.0;
    margin.bottom = 12.0 + metrics.height() * 2.6;
    double widest = metrics.horizontalAdvance(QStringLiteral("-0.000"));
    const double step = nice_step(y_axis_.view_max - y_axis_.view_min,
                                  std::max(2, static_cast<int>((height() - 40) / 48)));
    const double extent = std::max(std::abs(y_axis_.view_max), std::abs(y_axis_.view_min));
    const bool scientific = wants_scientific(extent, step);
    for (const Tick& tick : linear_ticks(y_axis_.view_min, y_axis_.view_max, step, scientific))
        widest = std::max(widest, metrics.horizontalAdvance(tick.label));
    if (!y_title_.isEmpty())
        margin.bottom += metrics.height() * 0.2;
    margin.left = 12.0 + widest + metrics.height() * (y_title_.isEmpty() ? 0.9 : 2.1);
    margin_cache_ = margin;
    margin_valid_ = true;
    return margin;
}

QRectF AnalysisPlot::plot_rect() const {
    const Margin margin = margin_valid_ ? margin_cache_ : compute_margin();
    QRectF rect = QRectF(this->rect()).adjusted(margin.left, margin.top, -margin.right, -margin.bottom);
    if (rect.width() < 1.0 || rect.height() < 1.0)
        return QRectF();
    return rect;
}

double AnalysisPlot::to_pixel_x(double value, const QRectF& rect) const {
    const double low = x_axis_.transform(x_axis_.view_min);
    const double high = x_axis_.transform(x_axis_.view_max);
    if (!(high > low))
        return rect.left();
    return rect.left() + (x_axis_.transform(value) - low) / (high - low) * rect.width();
}

double AnalysisPlot::to_pixel_y(double value, const QRectF& rect) const {
    const double low = y_axis_.transform(y_axis_.view_min);
    const double high = y_axis_.transform(y_axis_.view_max);
    if (!(high > low))
        return rect.bottom();
    return rect.bottom() - (y_axis_.transform(value) - low) / (high - low) * rect.height();
}

double AnalysisPlot::from_pixel_x(double pixel, const QRectF& rect) const {
    const double low = x_axis_.transform(x_axis_.view_min);
    const double high = x_axis_.transform(x_axis_.view_max);
    const double fraction = rect.width() > 0.0 ? (pixel - rect.left()) / rect.width() : 0.0;
    return x_axis_.inverse(low + fraction * (high - low));
}

double AnalysisPlot::from_pixel_y(double pixel, const QRectF& rect) const {
    const double low = y_axis_.transform(y_axis_.view_min);
    const double high = y_axis_.transform(y_axis_.view_max);
    const double fraction = rect.height() > 0.0 ? (rect.bottom() - pixel) / rect.height() : 0.0;
    return y_axis_.inverse(low + fraction * (high - low));
}

void AnalysisPlot::invalidate_layer() {
    layer_valid_ = false;
    margin_valid_ = false;
}

void AnalysisPlot::invalidate_points() {
    for (DisplayCache& cache : points_cache_)
        cache.valid = false;
    invalidate_layer();
}

const std::vector<QPointF>& AnalysisPlot::points_for(std::size_t index, int width, const QRectF&) {
    DisplayCache& cache = points_cache_[index];
    const SeriesState& state = series_[index];
    if (cache.valid && cache.width == width && cache.log_x == x_axis_.logarithmic &&
        cache.low == x_axis_.view_min && cache.high == x_axis_.view_max)
        return cache.points;
    cache.points = display_points(state.data.x, state.data.y, x_axis_, width, state.ordered);
    cache.valid = true;
    cache.width = width;
    cache.log_x = x_axis_.logarithmic;
    cache.low = x_axis_.view_min;
    cache.high = x_axis_.view_max;
    return cache.points;
}

void AnalysisPlot::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QPalette pal = palette();
    painter.fillRect(rect(), pal.color(QPalette::Base));
    if (series_.empty()) {
        painter.setPen(pal.color(QPalette::Mid));
        painter.drawText(rect(), Qt::AlignCenter, empty_text_);
        return;
    }
    const QRectF area = plot_rect();
    if (area.isEmpty())
        return;
    const qreal ratio = devicePixelRatioF();
    const QSize pixel_size(std::max(1, static_cast<int>(std::lround(width() * ratio))),
                           std::max(1, static_cast<int>(std::lround(height() * ratio))));
    if (!layer_valid_ || layer_.size() != pixel_size) {
        layer_ = QPixmap(pixel_size);
        layer_.setDevicePixelRatio(ratio);
        layer_.fill(Qt::transparent);
        QPainter layer_painter(&layer_);
        layer_painter.setRenderHint(QPainter::Antialiasing, true);
        draw_static_layer(layer_painter, area);
        layer_valid_ = true;
    }
    painter.drawPixmap(0, 0, layer_);
    draw_readout(painter, area);
}

void AnalysisPlot::draw_static_layer(QPainter& painter, const QRectF& rect) {
    draw_axes(painter, rect);
    draw_series(painter, rect);
    draw_legend(painter, rect);
}

void AnalysisPlot::draw_axes(QPainter& painter, const QRectF& rect) {
    const QPalette pal = palette();
    const QColor grid = pal.color(QPalette::Mid);
    const QColor text = pal.color(QPalette::WindowText);
    const QFontMetricsF metrics(font());

    const double x_step = nice_step(x_axis_.view_max - x_axis_.view_min,
                                    std::max(2, static_cast<int>(rect.width() / 96)));
    const double y_step = nice_step(y_axis_.view_max - y_axis_.view_min,
                                    std::max(2, static_cast<int>(rect.height() / 48)));
    const double x_extent = std::max(std::abs(x_axis_.view_max), std::abs(x_axis_.view_min));
    const double y_extent = std::max(std::abs(y_axis_.view_max), std::abs(y_axis_.view_min));
    const bool x_scientific = wants_scientific(x_extent, x_step);
    const bool y_scientific = wants_scientific(y_extent, y_step);
    const auto x_ticks = x_axis_.logarithmic ? logarithmic_ticks(x_axis_.view_min, x_axis_.view_max)
                                             : linear_ticks(x_axis_.view_min, x_axis_.view_max, x_step, x_scientific);
    const auto y_ticks = y_axis_.logarithmic ? logarithmic_ticks(y_axis_.view_min, y_axis_.view_max)
                                             : linear_ticks(y_axis_.view_min, y_axis_.view_max, y_step, y_scientific);

    painter.save();
    painter.setClipRect(rect);
    QPen grid_pen(grid, 1.0, Qt::DotLine);
    grid_pen.setColor(QColor(grid.red(), grid.green(), grid.blue(), 90));
    painter.setPen(grid_pen);
    for (const Tick& tick : x_ticks) {
        const double x = to_pixel_x(tick.value, rect);
        painter.drawLine(QPointF(x, rect.top()), QPointF(x, rect.bottom()));
    }
    for (const Tick& tick : y_ticks) {
        const double y = to_pixel_y(tick.value, rect);
        painter.drawLine(QPointF(rect.left(), y), QPointF(rect.right(), y));
    }
    painter.restore();

    painter.setPen(QPen(grid.darker(120), 1.0));
    painter.drawRect(rect);

    painter.setPen(text);
    for (const Tick& tick : x_ticks) {
        const double x = to_pixel_x(tick.value, rect);
        painter.drawLine(QPointF(x, rect.bottom()), QPointF(x, rect.bottom() + 4));
        const QRectF label(x - 50, rect.bottom() + 5, 100, metrics.height());
        painter.drawText(label, Qt::AlignHCenter | Qt::AlignTop, tick.label);
    }
    for (const Tick& tick : y_ticks) {
        const double y = to_pixel_y(tick.value, rect);
        painter.drawLine(QPointF(rect.left() - 4, y), QPointF(rect.left(), y));
        const QRectF label(0, y - metrics.height() / 2, rect.left() - 8, metrics.height());
        painter.drawText(label, Qt::AlignRight | Qt::AlignVCenter, tick.label);
    }

    if (!x_title_.isEmpty())
        painter.drawText(QRectF(rect.left(), rect.bottom() + metrics.height() * 1.7, rect.width(),
                                metrics.height() * 1.2),
                         Qt::AlignHCenter | Qt::AlignTop, x_title_);
    if (!y_title_.isEmpty()) {
        painter.save();
        painter.translate(metrics.height() * 1.25, rect.center().y());
        painter.rotate(-90.0);
        painter.drawText(QRectF(-rect.height() / 2, -metrics.height(), rect.height(), metrics.height()),
                         Qt::AlignCenter, y_title_);
        painter.restore();
    }
}

void AnalysisPlot::draw_series(QPainter& painter, const QRectF& rect) {
    painter.save();
    painter.setClipRect(rect.adjusted(-1, -1, 1, 1));
    const int width = std::max(1, static_cast<int>(rect.width()));
    for (std::size_t index = 0; index < series_.size(); ++index) {
        if (!series_[index].visible)
            continue;
        const QColor colour = series_[index].colour;
        // A cosmetic one-pixel pen keeps long polylines fast: Qt's stroker is
        // dramatically slower for wide, non-cosmetic pen outlines on paths with
        // thousands of segments.
        QPen pen(colour);
        pen.setWidthF(0.0);
        pen.setCosmetic(true);
        painter.setPen(pen);
        const std::vector<QPointF>& points = points_for(index, width, rect);
        QPolygonF polyline;
        polyline.reserve(static_cast<int>(points.size()));
        const auto flush = [&painter, &polyline] {
            if (polyline.size() >= 2)
                painter.drawPolyline(polyline);
            else if (polyline.size() == 1)
                painter.drawPoint(polyline.front());
            polyline.clear();
        };
        for (const QPointF& point : points) {
            if (!std::isfinite(point.y())) {
                flush();
                continue;
            }
            polyline.append(QPointF(to_pixel_x(point.x(), rect), to_pixel_y(point.y(), rect)));
        }
        flush();
        if (points.size() == 1 && std::isfinite(points.front().y())) {
            const QPointF mapped(to_pixel_x(points.front().x(), rect), to_pixel_y(points.front().y(), rect));
            painter.setBrush(colour);
            painter.drawEllipse(mapped, 2.5, 2.5);
            painter.setBrush(Qt::NoBrush);
        }
    }
    painter.restore();
}

void AnalysisPlot::draw_legend(QPainter& painter, const QRectF& rect) {
    legend_hits_.clear();
    if (!show_legend_ || series_.size() < 2)
        return;
    const QFontMetricsF metrics(painter.font());
    double width_needed = 0.0;
    for (const SeriesState& state : series_)
        width_needed = std::max(width_needed, metrics.horizontalAdvance(state.data.label));
    const double row = metrics.height() + 2.0;
    const double box_width = width_needed + 44.0;
    const double box_height = static_cast<double>(series_.size()) * row + 10.0;
    const QRectF box(rect.right() - box_width - 8.0, rect.top() + 8.0, box_width, box_height);
    painter.setPen(QPen(palette().color(QPalette::Mid), 1.0));
    painter.setBrush(QColor(palette().color(QPalette::Base).red(), palette().color(QPalette::Base).green(),
                            palette().color(QPalette::Base).blue(), 220));
    painter.drawRoundedRect(box, 4.0, 4.0);
    painter.setBrush(Qt::NoBrush);
    double y = box.top() + 5.0;
    for (std::size_t index = 0; index < series_.size(); ++index) {
        const SeriesState& state = series_[index];
        const QRectF row_rect(box.left() + 2.0, y, box.width() - 4.0, row);
        legend_hits_.push_back(row_rect);
        QColor colour = state.colour;
        if (!state.visible)
            colour.setAlpha(90);
        painter.setPen(QPen(colour, 2.0));
        painter.drawLine(QPointF(box.left() + 6.0, y + metrics.height() * 0.55),
                         QPointF(box.left() + 24.0, y + metrics.height() * 0.55));
        QFont label_font = painter.font();
        label_font.setStrikeOut(!state.visible);
        painter.setFont(label_font);
        painter.setPen(state.visible ? palette().color(QPalette::WindowText)
                                     : palette().color(QPalette::Mid));
        painter.drawText(QPointF(box.left() + 28.0, y + metrics.ascent()), state.data.label);
        painter.setFont(QFont{});
        y += row;
    }
}

bool AnalysisPlot::handle_legend_click(const QPointF& point) {
    for (std::size_t index = 0; index < legend_hits_.size(); ++index) {
        if (!legend_hits_[index].contains(point))
            continue;
        set_series_visible(index, !series_[index].visible);
        return true;
    }
    return false;
}

void AnalysisPlot::draw_readout(QPainter& painter, const QRectF& rect) {
    if (!cursor_inside_ || series_.empty())
        return;

    struct Candidate {
        std::size_t series{};
        std::size_t index{};
        double distance{std::numeric_limits<double>::infinity()};
    };
    std::optional<Candidate> best;
    const double target = x_axis_.transform(from_pixel_x(cursor_.x(), rect));
    for (std::size_t s = 0; s < series_.size(); ++s) {
        const SeriesState& state = series_[s];
        if (!state.visible)
            continue;
        const std::size_t count = std::min(state.data.x.size(), state.data.y.size());
        if (count == 0)
            continue;
        std::size_t index = 0;
        if (state.ordered) {
            const auto found = nearest_visible(state.data.x, x_axis_, from_pixel_x(cursor_.x(), rect));
            if (!found)
                continue;
            index = *found;
        } else {
            bool found = false;
            for (std::size_t i = 0; i < count; ++i) {
                if (!std::isfinite(state.data.x[i]) || !std::isfinite(state.data.y[i]) ||
                    !x_axis_.contains(state.data.x[i]))
                    continue;
                if (!found ||
                    std::abs(x_axis_.transform(state.data.x[i]) - target) <
                        std::abs(x_axis_.transform(state.data.x[index]) - target)) {
                    index = i;
                    found = true;
                }
            }
            if (!found)
                continue;
        }
        if (index >= state.data.y.size() || !std::isfinite(state.data.y[index]))
            continue;
        const double distance = std::abs(x_axis_.transform(state.data.x[index]) - target);
        if (!best || distance < best->distance)
            best = Candidate{s, index, distance};
    }
    if (!best)
        return;

    const SeriesState& state = series_[best->series];
    const double px = to_pixel_x(state.data.x[best->index], rect);
    const double py = to_pixel_y(state.data.y[best->index], rect);
    const QPalette pal = palette();
    painter.save();
    painter.setClipRect(rect);
    QPen pen(pal.color(QPalette::Mid), 1.0, Qt::DashLine);
    painter.setPen(pen);
    painter.drawLine(QPointF(px, rect.top()), QPointF(px, rect.bottom()));
    painter.drawLine(QPointF(rect.left(), py), QPointF(rect.right(), py));
    painter.restore();

    const QString x_value = QString::number(state.data.x[best->index], 'g', 8);
    const QString y_value = QString::number(state.data.y[best->index], 'g', 8);
    QString text = QStringLiteral("%1\n%2")
                       .arg(x_title_.isEmpty() ? x_value : QStringLiteral("%1 = %2").arg(x_title_, x_value))
                       .arg(y_title_.isEmpty() ? y_value : QStringLiteral("%1 = %2").arg(y_title_, y_value));
    if (series_.size() > 1)
        text = state.data.label + QLatin1Char('\n') + text;
    const QFontMetricsF metrics(font());
    const QRectF box = metrics.boundingRect(QRectF(0, 0, 320, 260), Qt::AlignLeft, text).adjusted(-6, -4, 6, 4);
    QPointF origin(px + 12, py - box.height() - 10);
    if (origin.x() + box.width() > rect.right())
        origin.setX(px - box.width() - 12);
    if (origin.y() < rect.top())
        origin.setY(py + 12);
    const QRectF placed(origin, box.size());
    painter.setPen(QPen(pal.color(QPalette::Mid), 1.0));
    painter.setBrush(pal.color(QPalette::Base));
    painter.drawRoundedRect(placed, 3, 3);
    painter.setPen(pal.color(QPalette::WindowText));
    painter.drawText(placed.adjusted(6, 4, -6, -4), Qt::AlignLeft | Qt::AlignVCenter, text);
}

void AnalysisPlot::handle_wheel(QWheelEvent* event) {
    const QRectF rect = plot_rect();
    if (rect.isEmpty())
        return;
    const double steps = static_cast<double>(event->angleDelta().y()) / 120.0;
    if (steps == 0.0)
        return;
    const double factor = std::pow(0.82, steps);
    const QPointF position = event->position();
    const Qt::KeyboardModifiers modifiers = event->modifiers();
    const bool both = modifiers.testFlag(Qt::ControlModifier);
    const bool only_y = !both && modifiers.testFlag(Qt::ShiftModifier);
    bool changed = false;
    if (!only_y) {
        const double anchor = rect.contains(position) ? from_pixel_x(position.x(), rect)
                                                      : 0.5 * (x_axis_.view_min + x_axis_.view_max);
        changed |= x_axis_.zoom(anchor, factor);
    }
    if (both || only_y) {
        const double anchor = rect.contains(position) ? from_pixel_y(position.y(), rect)
                                                      : 0.5 * (y_axis_.view_min + y_axis_.view_max);
        changed |= y_axis_.zoom(anchor, factor);
    }
    if (changed) {
        invalidate_layer();
        update();
    }
    event->accept();
}

void AnalysisPlot::wheelEvent(QWheelEvent* event) {
    handle_wheel(event);
}

void AnalysisPlot::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    invalidate_layer();
}

void AnalysisPlot::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    if (handle_legend_click(event->position())) {
        event->accept();
        return;
    }
    dragging_ = true;
    drag_both_ = event->modifiers().testFlag(Qt::ControlModifier);
    drag_start_ = event->pos();
    setCursor(Qt::ClosedHandCursor);
}

void AnalysisPlot::mouseMoveEvent(QMouseEvent* event) {
    const QRectF rect = plot_rect();
    if (dragging_ && !rect.isEmpty()) {
        const QPoint delta = event->pos() - drag_start_;
        drag_start_ = event->pos();
        bool changed = false;
        if (delta.x() != 0)
            changed |= x_axis_.pan(-static_cast<double>(delta.x()) / rect.width());
        if (drag_both_ && delta.y() != 0)
            changed |= y_axis_.pan(static_cast<double>(delta.y()) / rect.height());
        if (changed) {
            invalidate_layer();
            update();
        }
        return;
    }
    cursor_ = event->pos();
    cursor_inside_ = rect.contains(cursor_);
    update();
}

void AnalysisPlot::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && dragging_) {
        dragging_ = false;
        unsetCursor();
    }
}

void AnalysisPlot::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton)
        reset_view();
}

void AnalysisPlot::leaveEvent(QEvent*) {
    if (!dragging_) {
        cursor_inside_ = false;
        update();
    }
}

}  // namespace gmtools::gui
