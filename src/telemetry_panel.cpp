#include "data_analysis/telemetry_panel.hpp"

#include "data_analysis/csv.hpp"
#include "data_analysis/outliers.hpp"
#include "data_analysis/telemetry.hpp"

#include <wx/button.h>
#include <wx/choice.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/listctrl.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>
#include <utility>

namespace data_analysis {
namespace {

const wxColour canvas_colour(241, 245, 249);
const wxColour card_colour(255, 255, 255);
const wxColour plot_colour(248, 250, 252);
const wxColour ink_colour(15, 23, 42);
const wxColour muted_colour(71, 85, 105);
const wxColour grid_colour(221, 231, 239);
const wxColour border_colour(203, 213, 225);
const wxColour curve_colour(15, 118, 110);
const wxColour outlier_colour(194, 65, 12);

wxString number(double value)
{
    return wxString::Format("%.8g", value);
}

double axis_value(const Dataset& dataset, std::size_t row, std::optional<std::size_t> column)
{
    return column ? dataset.rows[row][*column] : static_cast<double>(row + 1);
}

wxString sample_value(double value)
{
    char digits[32];
    const auto formatted = std::to_chars(digits, digits + sizeof(digits), value);
    return wxString::FromUTF8(digits, static_cast<std::size_t>(formatted.ptr - digits));
}

std::size_t source_line(const Dataset& dataset, std::size_t row)
{
    return dataset.source_lines.empty() ? row + 1 : dataset.source_lines[row];
}

struct PlotSlice {
    std::size_t first;
    std::size_t end;
    std::size_t focus;
};

class AxisRange {
public:
    AxisRange(double minimum, double maximum)
        : minimum_(minimum), maximum_(maximum)
    {
        std::frexp(std::max(std::abs(minimum), std::abs(maximum)), &exponent_);
        low_ = std::scalbn(minimum, -exponent_);
        high_ = std::scalbn(maximum, -exponent_);
        if (!constant()) {
            while (precision_ < 17 && (label(0) == label(0.2) || label(0.8) == label(1))) {
                ++precision_;
            }
        }
    }

    bool constant() const { return minimum_ == maximum_; }

    double position(double value) const
    {
        if (constant()) {
            return 0.5;
        }
        return (std::scalbn(value, -exponent_) - low_) / (high_ - low_);
    }

    wxString label(double fraction) const
    {
        const double scaled = std::clamp(low_ + fraction * (high_ - low_), low_, high_);
        return format(std::scalbn(scaled, exponent_));
    }

    wxString format(double value) const { return wxString::Format("%.*g", precision_, value); }

private:
    double minimum_;
    double maximum_;
    double low_;
    double high_;
    int exponent_;
    int precision_ = 8;
};

}  // namespace

class TelemetryPlot final : public wxPanel {
public:
    explicit TelemetryPlot(wxWindow* parent) : wxPanel(parent, wxID_ANY)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetDoubleBuffered(true);
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
        Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
            Refresh(false);
            event.Skip();
        });
    }

    wxString set_view(std::shared_ptr<const Dataset> data, std::optional<std::size_t> x_column,
                      std::size_t y_column, const wxString& x_label, const wxString& y_label,
                      std::shared_ptr<const OutlierReport> outliers = nullptr,
                      std::optional<PlotSlice> slice = std::nullopt)
    {
        dataset_ = std::move(data);
        outliers_ = std::move(outliers);
        slice_ = slice;
        x_column_ = x_column;
        y_column_ = y_column;
        x_label_ = x_label;
        y_label_ = y_label;
        if (!dataset_ || dataset_->rows.empty()) {
            Refresh(false);
            return {};
        }

        const std::size_t first = slice_ ? slice_->first : 0;
        const std::size_t end = slice_ ? slice_->end : dataset_->rows.size();
        double min_x = axis_value(*dataset_, first, x_column_);
        double max_x = min_x;
        double min_y = dataset_->rows[first][y_column_];
        double max_y = min_y;
        peak_row_ = first;
        for (std::size_t row = first + 1; row < end; ++row) {
            const auto& values = dataset_->rows[row];
            const double x = axis_value(*dataset_, row, x_column_);
            min_x = std::min(min_x, x);
            max_x = std::max(max_x, x);
            min_y = std::min(min_y, values[y_column_]);
            if (values[y_column_] > max_y) {
                max_y = values[y_column_];
                peak_row_ = row;
            }
        }
        x_range_ = AxisRange(min_x, max_x);
        y_range_ = AxisRange(min_y, max_y);
        Refresh(false);
        return wxString::Format(wxString::FromUTF8(u8"%s 峰值 %s · %s = %s"), y_label_, y_range_.format(max_y), x_label_,
                                x_range_.format(axis_value(*dataset_, peak_row_, x_column_)));
    }

private:
    void paint()
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize size = GetClientSize();
        dc.SetBackground(wxBrush(canvas_colour));
        dc.Clear();
        dc.SetBrush(wxBrush(card_colour));
        dc.SetPen(wxPen(border_colour));
        dc.DrawRoundedRectangle(0, 0, size.x, size.y, FromDIP(10));
        dc.SetFont(GetFont());
        dc.SetTextForeground(muted_colour);

        if (!dataset_ || dataset_->rows.empty()) {
            const auto message = wxString::FromUTF8(u8"导入 CSV 后可以查看曲线。");
            const wxSize text = dc.GetTextExtent(message);
            dc.DrawText(message, (size.x - text.x) / 2, (size.y - text.y) / 2);
            return;
        }

        constexpr int y_divisions = 4;
        const int margin = FromDIP(12);
        const int vertical_padding = FromDIP(size.y < FromDIP(210) ? 5 : 8);
        const int text_height = dc.GetCharHeight();
        int left = margin;
        for (int i = 0; i <= y_divisions; ++i) {
            left = std::max(left, dc.GetTextExtent(y_range_.label(i / double(y_divisions))).x + margin * 2);
        }
        const int top = text_height + 2 * vertical_padding;
        const int width = size.x - left - margin * 3;
        const int height = size.y - top - 2 * text_height - 3 * vertical_padding;
        if (width < FromDIP(80) || height < FromDIP(45)) {
            return;
        }
        const int right = left + width;
        const int bottom = top + height;
        dc.SetBrush(wxBrush(plot_colour));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(left, top, width, height);
        auto label_font = GetFont();
        label_font.SetWeight(wxFONTWEIGHT_SEMIBOLD);
        dc.SetFont(label_font);
        dc.SetTextForeground(ink_colour);
        dc.DrawText(wxControl::Ellipsize(y_label_, dc, wxELLIPSIZE_END, size.x - 2 * margin),
                    margin * 2, vertical_padding);
        dc.SetFont(GetFont());
        dc.SetTextForeground(muted_colour);
        const int maximum_x_label = std::max({dc.GetTextExtent(x_range_.label(0)).x,
                                               dc.GetTextExtent(x_range_.label(0.5)).x,
                                               dc.GetTextExtent(x_range_.label(1)).x});
        const int x_divisions = std::clamp(width / (maximum_x_label + 2 * margin), 1, 5);
        dc.SetPen(wxPen(grid_colour));
        for (int i = 0; i <= y_divisions; ++i) {
            if (y_range_.constant() && i != y_divisions / 2) {
                continue;
            }
            const double fraction = i / double(y_divisions);
            const int y = bottom - int(std::lround(fraction * height));
            const auto label = y_range_.label(fraction);
            dc.DrawLine(left, y, right, y);
            dc.DrawText(label, left - margin - dc.GetTextExtent(label).x, y - text_height / 2);
        }
        const int x_ticks = x_range_.constant() ? 1 : x_divisions + 1;
        for (int i = 0; i < x_ticks; ++i) {
            const double fraction = x_range_.constant() ? 0.5 : i / double(x_divisions);
            const int x = left + int(std::lround(fraction * width));
            const auto label = x_range_.label(fraction);
            const int label_width = dc.GetTextExtent(label).x;
            dc.DrawLine(x, top, x, bottom);
            const int label_left = std::clamp(x - label_width / 2, 0, std::max(0, size.x - label_width));
            dc.DrawText(label, label_left, bottom + vertical_padding / 2);
        }
        dc.SetFont(label_font);
        dc.SetTextForeground(ink_colour);
        const auto x_label = wxControl::Ellipsize(x_label_, dc, wxELLIPSIZE_END, width);
        dc.DrawText(x_label, left + (width - dc.GetTextExtent(x_label).x) / 2,
                    bottom + text_height + vertical_padding);
        dc.SetPen(wxPen(border_colour));
        dc.DrawLine(left, top, left, bottom);
        dc.DrawLine(left, bottom, right, bottom);

        const auto point_at = [&](std::size_t row) {
            const double x = axis_value(*dataset_, row, x_column_);
            const double y = dataset_->rows[row][y_column_];
            return wxPoint(left + int(std::lround(x_range_.position(x) * width)),
                           bottom - int(std::lround(y_range_.position(y) * height)));
        };

        std::unique_ptr<wxGraphicsContext> graphics(wxGraphicsContext::Create(dc));
        wxGraphicsPath line;
        wxGraphicsPath starts;
        const wxPen curve_pen(curve_colour, FromDIP(2));
        if (graphics) {
            graphics->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            graphics->SetPen(curve_pen);
            line = graphics->CreatePath();
            starts = graphics->CreatePath();
        } else {
            dc.SetPen(curve_pen);
            dc.SetBrush(wxBrush(curve_colour));
        }
        wxPoint last_point;
        double last_x = 0;
        const int radius = FromDIP(2);
        const std::size_t first = slice_ ? slice_->first : 0;
        const std::size_t end = slice_ ? slice_->end : dataset_->rows.size();
        for (std::size_t row = first; row < end; ++row) {
            const double x = axis_value(*dataset_, row, x_column_);
            const auto point = point_at(row);
            if (row == first || x <= last_x) {
                if (graphics) {
                    line.MoveToPoint(point.x, point.y);
                    if (row == first || point != last_point) {
                        starts.AddCircle(point.x, point.y, radius);
                    }
                } else {
                    dc.DrawCircle(point, radius);
                }
            } else if (point != last_point) {
                if (graphics) {
                    line.AddLineToPoint(point.x, point.y);
                } else {
                    dc.DrawLine(last_point, point);
                }
            }
            last_x = x;
            last_point = point;
        }
        if (graphics) {
            graphics->StrokePath(line);
            graphics->SetBrush(wxBrush(curve_colour));
            graphics->FillPath(starts, wxWINDING_RULE);
        }

        const int marker_radius = FromDIP(4);
        const auto highlight = [&](const wxPoint& point, const wxColour& colour) {
            const wxPen ring(card_colour, FromDIP(2));
            const wxBrush fill(colour);
            if (graphics) {
                graphics->SetPen(ring);
                graphics->SetBrush(fill);
                graphics->DrawEllipse(point.x - marker_radius, point.y - marker_radius,
                                      2 * marker_radius, 2 * marker_radius);
            } else {
                dc.SetPen(ring);
                dc.SetBrush(fill);
                dc.DrawCircle(point, marker_radius);
            }
        };
        if (slice_) {
            highlight(point_at(slice_->focus), outlier_colour);
            return;
        }
        highlight(point_at(peak_row_), curve_colour);
        if (outliers_) {
            for (const auto& point : outliers_->points) {
                if (point.column == y_column_ && point.row < dataset_->rows.size()) {
                    highlight(point_at(point.row), outlier_colour);
                }
            }
        }
    }

    std::shared_ptr<const Dataset> dataset_;
    std::shared_ptr<const OutlierReport> outliers_;
    std::optional<PlotSlice> slice_;
    std::optional<std::size_t> x_column_;
    std::size_t y_column_ = 0;
    std::size_t peak_row_ = 0;
    wxString x_label_;
    wxString y_label_;
    AxisRange x_range_{0, 0};
    AxisRange y_range_{0, 0};
};

TelemetryPanel::TelemetryPanel(wxWindow* parent) : wxPanel(parent)
{
    SetBackgroundColour(canvas_colour);
    const int spacing = FromDIP(12);
    auto* layout = new wxBoxSizer(wxVERTICAL);
    filters_ = new wxPanel(this);
    filters_->SetBackgroundColour(card_colour);
    auto* axes = new wxBoxSizer(wxHORIZONTAL);
    auto* x_label = new wxStaticText(filters_, wxID_ANY, wxString::FromUTF8(u8"横轴"));
    x_choice_ = new wxChoice(filters_, wxID_ANY);
    auto* y_label = new wxStaticText(filters_, wxID_ANY, wxString::FromUTF8(u8"纵轴"));
    y_choice_ = new wxChoice(filters_, wxID_ANY);
    auto emphasis_font = GetFont();
    emphasis_font.SetWeight(wxFONTWEIGHT_SEMIBOLD);
    x_label->SetFont(emphasis_font);
    y_label->SetFont(emphasis_font);
    x_label->SetForegroundColour(ink_colour);
    y_label->SetForegroundColour(ink_colour);
    x_choice_->SetName(x_label->GetLabel());
    y_choice_->SetName(y_label->GetLabel());
    x_choice_->SetMinSize(wxSize(FromDIP(104), -1));
    y_choice_->SetMinSize(wxSize(FromDIP(104), -1));
    axes->Add(x_label, 0, wxRIGHT | wxALIGN_CENTER_VERTICAL, spacing);
    axes->Add(x_choice_, 1, wxRIGHT | wxALIGN_CENTER_VERTICAL, spacing * 2);
    axes->Add(y_label, 0, wxRIGHT | wxALIGN_CENTER_VERTICAL, spacing);
    axes->Add(y_choice_, 1, wxALIGN_CENTER_VERTICAL);
    auto* filter_layout = new wxBoxSizer(wxVERTICAL);
    filter_layout->Add(axes, 0, wxEXPAND | wxALL, spacing);
    filters_->SetSizer(filter_layout);
    layout->Add(filters_, 0, wxEXPAND | wxALL, spacing);

    auto* metrics = new wxBoxSizer(wxHORIZONTAL);
    peak_ = new wxStaticText(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    peak_->SetForegroundColour(curve_colour);
    peak_->SetFont(emphasis_font);
    legend_ = new wxStaticText(this, wxID_ANY, wxString::FromUTF8(u8"● 异常候选"));
    legend_->SetForegroundColour(outlier_colour);
    legend_->Hide();
    return_to_curve_ = new wxButton(this, wxID_ANY, wxString::FromUTF8(u8"返回完整曲线"));
    return_to_curve_->Hide();
    plot_ = new TelemetryPlot(this);
    context_rows_ = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                  wxLC_REPORT | wxLC_SINGLE_SEL);
    context_rows_->SetName(wxString::FromUTF8(u8"原始记录和邻近采样"));
    context_rows_->SetMinSize(wxSize(FromDIP(278), -1));
    context_rows_->AppendColumn(wxString::FromUTF8(u8"原始行"), wxLIST_FORMAT_RIGHT, FromDIP(72));
    context_rows_->AppendColumn(wxString::FromUTF8(u8"时间"), wxLIST_FORMAT_RIGHT, FromDIP(90));
    context_rows_->AppendColumn(wxString::FromUTF8(u8"采样值"), wxLIST_FORMAT_RIGHT, FromDIP(94));
    context_rows_->Hide();
    sampling_ = new wxStaticText(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    sampling_->SetForegroundColour(muted_colour);
    metrics->Add(peak_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, spacing);
    metrics->Add(legend_, 0, wxALIGN_CENTER_VERTICAL);
    metrics->Add(return_to_curve_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, spacing);
    layout->Add(metrics, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, spacing * 2);
    auto* plot_layout = new wxBoxSizer(wxHORIZONTAL);
    plot_layout->Add(plot_, 1, wxEXPAND);
    plot_layout->Add(context_rows_, 0, wxEXPAND | wxLEFT, spacing);
    layout->Add(plot_layout, 1, wxEXPAND | wxLEFT | wxRIGHT, spacing);
    layout->Add(sampling_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, spacing);
    SetSizer(layout);

    x_choice_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        update_plot();
        update_sampling();
    });
    y_choice_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { update_plot(); });
    return_to_curve_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        hide_context();
        update_plot();
        update_sampling();
    });
    set_dataset(nullptr);
}

void TelemetryPanel::set_dataset(std::shared_ptr<const Dataset> dataset,
                                 std::shared_ptr<const OutlierReport> outliers)
{
    hide_context();
    const bool same_columns = dataset_ && dataset && dataset_->columns == dataset->columns;
    dataset_ = std::move(dataset);
    outliers_ = std::move(outliers);
    if (same_columns) {
        update_plot();
        update_sampling();
        return;
    }
    x_choice_->Clear();
    y_choice_->Clear();
    x_choice_->Append(wxString::FromUTF8(u8"数据行序号"));
    int x_selection = 0;
    int y_selection = wxNOT_FOUND;
    if (dataset_ && !dataset_->columns.empty()) {
        for (const auto& name : dataset_->columns) {
            const auto label = wxString::FromUTF8(name);
            x_choice_->Append(label);
            y_choice_->Append(label);
        }
        if (const auto time = find_time_column(*dataset_)) {
            x_selection = static_cast<int>(*time) + 1;
        }
        y_selection = x_selection == 1 && dataset_->columns.size() > 1 ? 1 : 0;
    }
    x_choice_->SetSelection(x_selection);
    y_choice_->SetSelection(y_selection);
    x_choice_->Enable(y_selection != wxNOT_FOUND);
    y_choice_->Enable(y_selection != wxNOT_FOUND);
    update_plot();
    update_sampling();
}

void TelemetryPanel::inspect_outlier(std::shared_ptr<const Dataset> source, const Outlier& point)
{
    if (!source || point.row >= source->rows.size() || point.column >= source->columns.size()) {
        return;
    }
    constexpr std::size_t neighbours = 5;
    const PlotSlice slice{
        point.row - std::min(point.row, neighbours),
        point.row + std::min(neighbours, source->rows.size() - point.row - 1) + 1,
        point.row
    };
    const auto time_column = find_time_column(*source);
    const auto x_label = time_column ? wxString::FromUTF8(source->columns[*time_column])
                                     : wxString::FromUTF8(u8"数据行序号");
    const auto y_label = wxString::FromUTF8(source->columns[point.column]);
    const auto selected_label = wxString::Format(wxString::FromUTF8(u8"原始记录 · 第 %zu 行 · %s = %s"),
        source_line(*source, point.row), y_label, sample_value(source->rows[point.row][point.column]));
    peak_->SetLabelText(selected_label);
    peak_->SetToolTip(selected_label);
    legend_->SetLabelText(wxString::FromUTF8(u8"● 所选异常"));
    legend_->Show();

    wxListItem column;
    column.SetText(x_label);
    context_rows_->SetColumn(1, column);
    context_rows_->DeleteAllItems();
    for (std::size_t row = slice.first; row < slice.end; ++row) {
        const long index = context_rows_->InsertItem(static_cast<long>(row - slice.first),
                                                     wxString::Format("%zu", source_line(*source, row)));
        context_rows_->SetItem(index, 1, sample_value(axis_value(*source, row, time_column)));
        context_rows_->SetItem(index, 2, sample_value(source->rows[row][point.column]));
        if (row == point.row) {
            context_rows_->SetItemBackgroundColour(index, wxColour(255, 237, 213));
            context_rows_->SetItemTextColour(index, outlier_colour);
        }
    }
    auto explanation = wxString::FromUTF8(u8"按原始记录顺序预览，最多显示前后各 5 条采样。");
    if (point.lower && point.value < *point.lower) {
        explanation.Prepend(wxString::Format(wxString::FromUTF8(u8"低于参考下限 %s · "), number(*point.lower)));
    } else if (point.upper && point.value > *point.upper) {
        explanation.Prepend(wxString::Format(wxString::FromUTF8(u8"高于参考上限 %s · "), number(*point.upper)));
    }
    sampling_->SetLabelText(explanation);
    sampling_->SetToolTip(explanation);
    filters_->Hide();
    context_rows_->Show();
    return_to_curve_->Show();
    plot_->set_view(std::move(source), time_column, point.column, x_label, y_label, nullptr, slice);
    Layout();
    context_rows_->EnsureVisible(static_cast<long>(point.row - slice.first));
}

void TelemetryPanel::hide_context()
{
    if (!context_rows_->IsShown()) {
        return;
    }
    context_rows_->Hide();
    return_to_curve_->Hide();
    legend_->SetLabelText(wxString::FromUTF8(u8"● 异常候选"));
    filters_->Show();
}

void TelemetryPanel::update_plot()
{
    const int x = x_choice_->GetSelection();
    const int y = y_choice_->GetSelection();
    if (!dataset_ || y == wxNOT_FOUND || dataset_->rows.empty()) {
        plot_->set_view(nullptr, std::nullopt, 0, {}, {});
        peak_->SetLabelText(wxEmptyString);
        peak_->UnsetToolTip();
        legend_->Hide();
        return;
    }
    std::optional<std::size_t> x_column;
    if (x > 0) {
        x_column = static_cast<std::size_t>(x - 1);
    }
    const auto y_column = static_cast<std::size_t>(y);
    const auto peak = plot_->set_view(dataset_, x_column, y_column,
                                      x_choice_->GetStringSelection(), y_choice_->GetStringSelection(), outliers_);
    peak_->SetLabelText(peak);
    peak_->SetToolTip(peak);
    legend_->Show(outliers_ && std::any_of(outliers_->points.cbegin(), outliers_->points.cend(),
        [&](const auto& point) { return point.column == y_column; }));
    Layout();
}

void TelemetryPanel::update_sampling()
{
    wxString status;
    const int x = x_choice_->GetSelection();
    if (!dataset_ || dataset_->rows.empty()) {
        sampling_->SetLabelText(wxEmptyString);
        sampling_->UnsetToolTip();
        Layout();
        return;
    }
    if (x > 0) {
        const auto checks = summarize_sampling(*dataset_, static_cast<std::size_t>(x - 1));
        const auto median = checks.median_positive_interval ? number(*checks.median_positive_interval)
                                                            : wxString::FromUTF8(u8"—");
        status = wxString::Format(wxString::FromUTF8(u8"相邻重复 %zu 次 · 倒退 %zu 次 · 正向间隔中位数 %s · 重复或倒退处断线"),
                                  checks.duplicate_count, checks.backward_count, median);
    } else {
        status = wxString::FromUTF8(u8"按 CSV 数据行顺序绘图，行序号从 1 开始。");
    }
    sampling_->SetLabelText(status);
    sampling_->SetToolTip(status);
    Layout();
}

}  // namespace data_analysis
