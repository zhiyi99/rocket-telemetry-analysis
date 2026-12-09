#include "data_analysis/analysis.hpp"
#include "data_analysis/csv.hpp"
#include "data_analysis/outliers.hpp"
#include "data_analysis/telemetry_panel.hpp"

#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/grid.h>
#include <wx/notebook.h>
#include <wx/wx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {

using data_analysis::AnalysisResult;
using data_analysis::Dataset;
using data_analysis::OutlierReport;

const wxColour ink(15, 23, 42);
const wxColour muted(71, 85, 105);
const wxColour backdrop(241, 245, 249);
const wxColour border(226, 232, 240);
const wxColour teal(15, 118, 110);
const wxColour amber(146, 64, 14);

wxString from_utf8(std::string_view text)
{
    return wxString::FromUTF8(text.data(), text.size());
}

wxString statistic(const std::optional<double>& value)
{
    return value ? wxString::Format("%.8g", *value) : from_utf8(u8"—");
}

void emphasize(wxWindow* window, int added_points)
{
    auto font = window->GetFont();
    font.SetPointSize(font.GetPointSize() + added_points);
    font.SetWeight(wxFONTWEIGHT_BOLD);
    window->SetFont(font);
}

constexpr std::array<const char*, 8> summary_headers = {
    u8"变量", u8"均值", u8"样本标准差", u8"最小值", u8"第 1 四分位数",
    u8"中位数", u8"第 3 四分位数", u8"最大值"
};

class SummaryTable final : public wxGridTableBase {
public:
    explicit SummaryTable(std::shared_ptr<const AnalysisResult> result)
        : result_(std::move(result)) {}

    int GetNumberRows() override { return static_cast<int>(result_->columns.size()); }
    int GetNumberCols() override { return static_cast<int>(summary_headers.size()); }

    wxString GetColLabelValue(int col) override { return from_utf8(summary_headers[col]); }

    wxString GetValue(int row, int col) override
    {
        const auto& stats = result_->columns[row];
        if (col == 0) {
            return from_utf8(stats.name);
        }
        const std::array<std::optional<double>, 7> values = {
            stats.mean, stats.standard_deviation, stats.minimum, stats.q1,
            stats.median, stats.q3, stats.maximum
        };
        return statistic(values[col - 1]);
    }

    void SetValue(int, int, const wxString&) override {}

private:
    std::shared_ptr<const AnalysisResult> result_;
};

class PearsonTable final : public wxGridTableBase {
public:
    explicit PearsonTable(std::shared_ptr<const AnalysisResult> result)
        : result_(std::move(result)) {}

    int GetNumberRows() override { return static_cast<int>(result_->columns.size()); }
    int GetNumberCols() override { return GetNumberRows(); }

    wxString GetRowLabelValue(int row) override { return from_utf8(result_->columns[row].name); }
    wxString GetColLabelValue(int col) override { return GetRowLabelValue(col); }

    wxString GetValue(int row, int col) override
    {
        const auto& value = result_->pearson[row][col];
        return value ? wxString::Format("%.3f", *value) : from_utf8(u8"—");
    }

    void SetValue(int, int, const wxString&) override {}

    wxGridCellAttr* GetAttr(int row, int col, wxGridCellAttr::wxAttrKind kind) override
    {
        if (kind != wxGridCellAttr::Any || row < 0 || col < 0) {
            return wxGridTableBase::GetAttr(row, col, kind);
        }

        auto* attr = new wxGridCellAttr;
        const auto& value = result_->pearson[row][col];
        if (!value) {
            attr->SetBackgroundColour(wxColour(238, 241, 245));
        } else {
            const auto shade = static_cast<unsigned char>(66 * std::min(1.0, std::abs(*value)));
            if (*value < 0.0) {
                attr->SetBackgroundColour(wxColour(255, 255 - shade, 255 - shade));
            } else {
                attr->SetBackgroundColour(wxColour(255 - shade, 255 - shade / 3, 255 - shade / 2));
            }
        }
        attr->SetTextColour(wxColour(24, 34, 48));
        return attr;
    }

private:
    std::shared_ptr<const AnalysisResult> result_;
};

class OutlierTable final : public wxGridTableBase {
public:
    OutlierTable(std::shared_ptr<const Dataset> data, std::shared_ptr<const OutlierReport> report)
        : data_(std::move(data)), report_(std::move(report)) {}

    int GetNumberRows() override { return static_cast<int>(report_->points.size()); }
    int GetNumberCols() override { return static_cast<int>(headers.size()); }
    wxString GetColLabelValue(int col) override { return from_utf8(headers[col]); }

    wxString GetValue(int row, int col) override
    {
        const auto& point = report_->points[row];
        switch (col) {
        case 0:
            return wxString::Format("%zu", data_->source_lines.empty() ? point.row + 1 : data_->source_lines[point.row]);
        case 1:
            return from_utf8(data_->columns[point.column]);
        case 2:
            return statistic(point.value);
        case 3:
            return statistic(point.lower);
        case 4:
            return statistic(point.upper);
        default:
            return {};
        }
    }

    void SetValue(int, int, const wxString&) override {}

    wxGridCellAttr* GetAttr(int row, int col, wxGridCellAttr::wxAttrKind kind) override
    {
        if (col != 2 || kind != wxGridCellAttr::Any) {
            return wxGridTableBase::GetAttr(row, col, kind);
        }
        auto* attr = new wxGridCellAttr;
        attr->SetTextColour(amber);
        attr->SetBackgroundColour(wxColour(255, 247, 237));
        return attr;
    }

private:
    static constexpr std::array<const char*, 5> headers = {
        u8"原始行号", u8"变量", u8"原始值", u8"参考下限", u8"参考上限"
    };
    std::shared_ptr<const Dataset> data_;
    std::shared_ptr<const OutlierReport> report_;
};

class AnalysisFrame final : public wxFrame {
public:
    AnalysisFrame()
        : wxFrame(nullptr, wxID_ANY, from_utf8(u8"火箭遥测数据分析"))
    {
        auto* panel = new wxPanel(this);
        panel->SetBackgroundColour(backdrop);
        auto* layout = new wxBoxSizer(wxVERTICAL);
        const int spacing = FromDIP(16);
        layout->Add(make_header(panel), 0, wxEXPAND);

        auto* metrics = new wxGridSizer(1, 3, 0, FromDIP(10));
        add_metric(panel, metrics, u8"参与分析 / 可用行", teal, analyzed_);
        add_metric(panel, metrics, u8"IQR 标记的可疑行", amber, flagged_);
        add_metric(panel, metrics, u8"导入时跳过的缺失行", ink, missing_);
        layout->Add(metrics, 0, wxEXPAND | wxALL, spacing);

        tabs_ = new wxNotebook(panel, wxID_ANY);
        telemetry_ = new data_analysis::TelemetryPanel(tabs_);
        tabs_->AddPage(telemetry_, from_utf8(u8"遥测曲线"), true);
        tabs_->AddPage(make_quality_page(tabs_), from_utf8(u8"数据质量"));
        summary_ = add_tab(tabs_, u8"描述统计", u8"样本标准差至少需要两条记录。");
        pearson_ = add_tab(tabs_, u8"Pearson 相关矩阵",
                           u8"红色 −1 负相关 · 0 无线性相关 · 绿色 +1 正相关 · — 无法计算");
        layout->Add(tabs_, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, spacing);
        panel->SetSizer(layout);
        auto* frame_layout = new wxBoxSizer(wxVERTICAL);
        frame_layout->Add(panel, 1, wxEXPAND);
        SetSizer(frame_layout);

        SetClientSize(FromDIP(wxSize(1020, 610)));
        SetMinClientSize(FromDIP(wxSize(730, 520)));
        load_demo();
        Centre();
    }

private:
    wxPanel* make_header(wxWindow* parent)
    {
        auto* panel = new wxPanel(parent);
        panel->SetBackgroundColour(ink);
        const int inset = FromDIP(16);

        auto* text = new wxBoxSizer(wxVERTICAL);
        auto* title = new wxStaticText(panel, wxID_ANY, from_utf8(u8"火箭遥测数据分析"));
        emphasize(title, 8);
        title->SetForegroundColour(*wxWHITE);
        source_ = new wxStaticText(panel, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                   wxDefaultSize, wxST_ELLIPSIZE_MIDDLE);
        source_->SetForegroundColour(border);
        text->Add(title, 0, wxBOTTOM, FromDIP(4));
        text->Add(source_, 0, wxEXPAND);

        auto* actions = new wxBoxSizer(wxVERTICAL);
        auto* buttons = new wxBoxSizer(wxHORIZONTAL);
        auto* demo = new wxButton(panel, wxID_ANY, from_utf8(u8"载入模拟数据"));
        auto* open = new wxButton(panel, wxID_OPEN, from_utf8(u8"导入 CSV…"));
        demo->SetBackgroundColour(*wxWHITE);
        demo->SetForegroundColour(ink);
        open->SetBackgroundColour(teal);
        open->SetForegroundColour(*wxWHITE);
        demo->SetMinSize(FromDIP(wxSize(112, 34)));
        open->SetMinSize(FromDIP(wxSize(112, 34)));
        buttons->Add(demo, 0, wxRIGHT, FromDIP(8));
        buttons->Add(open);
        actions->Add(buttons, 0, wxALIGN_RIGHT | wxBOTTOM, FromDIP(5));
        skip_missing_ = new wxCheckBox(panel, wxID_ANY, from_utf8(u8"导入时跳过含缺失值的行"));
        skip_missing_->SetForegroundColour(border);
        skip_missing_->SetToolTip(from_utf8(u8"识别空值、NA、N/A、NULL 和 NaN，并显示跳过的行数。"));
        actions->Add(skip_missing_, 0, wxALIGN_RIGHT);

        auto* header = new wxBoxSizer(wxHORIZONTAL);
        header->Add(text, 1, wxALIGN_CENTER_VERTICAL | wxALL, inset);
        header->Add(actions, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM | wxRIGHT, inset);
        panel->SetSizer(header);
        open->Bind(wxEVT_BUTTON, &AnalysisFrame::open_csv, this);
        demo->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { load_demo(); });
        return panel;
    }

    void add_metric(wxWindow* parent, wxSizer* metrics, const char* label, const wxColour& color,
                    wxStaticText*& value)
    {
        auto* card = new wxPanel(parent);
        card->SetBackgroundColour(*wxWHITE);
        auto* layout = new wxBoxSizer(wxVERTICAL);
        auto* caption = new wxStaticText(card, wxID_ANY, from_utf8(label));
        caption->SetForegroundColour(muted);
        value = new wxStaticText(card, wxID_ANY, "0");
        value->SetForegroundColour(color);
        emphasize(value, 7);
        const int inset = FromDIP(12);
        layout->Add(caption, 0, wxLEFT | wxRIGHT | wxTOP, inset);
        layout->Add(value, 0, wxLEFT | wxRIGHT | wxBOTTOM, inset);
        card->SetSizer(layout);
        metrics->Add(card, 0, wxEXPAND);
    }

    wxGrid* make_grid(wxWindow* parent)
    {
        auto* grid = new wxGrid(parent, wxID_ANY);
        grid->CreateGrid(0, 0);
        grid->EnableEditing(false);
        grid->SetDefaultCellAlignment(wxALIGN_CENTER, wxALIGN_CENTER);
        grid->SetDefaultCellOverflow(false);
        grid->SetDefaultCellBackgroundColour(*wxWHITE);
        grid->SetDefaultCellTextColour(ink);
        grid->SetGridLineColour(border);
        grid->SetLabelBackgroundColour(backdrop);
        grid->SetLabelTextColour(muted);
        grid->SetSelectionBackground(wxColour(204, 251, 241));
        grid->SetSelectionForeground(ink);
        grid->SetDefaultRowSize(FromDIP(34));
        grid->SetColLabelSize(FromDIP(36));
        grid->SetMargins(0, 0);
        return grid;
    }

    wxGrid* add_tab(wxNotebook* tabs, const char* tab_title, const char* note)
    {
        auto* page = new wxPanel(tabs);
        page->SetBackgroundColour(*wxWHITE);
        auto* layout = new wxBoxSizer(wxVERTICAL);
        auto* grid = make_grid(page);
        const int spacing = FromDIP(12);
        layout->Add(grid, 1, wxEXPAND | wxALL, spacing);
        auto* caption = new wxStaticText(page, wxID_ANY, from_utf8(note));
        caption->SetForegroundColour(muted);
        layout->Add(caption, 0, wxLEFT | wxRIGHT | wxBOTTOM, spacing);
        page->SetSizer(layout);
        tabs->AddPage(page, from_utf8(tab_title));
        return grid;
    }

    wxPanel* make_quality_page(wxWindow* parent)
    {
        auto* page = new wxPanel(parent);
        page->SetBackgroundColour(*wxWHITE);
        const int spacing = FromDIP(12);
        auto* layout = new wxBoxSizer(wxVERTICAL);
        auto* controls = new wxBoxSizer(wxHORIZONTAL);
        auto* label = new wxStaticText(page, wxID_ANY, from_utf8(u8"IQR 阈值"));
        threshold_ = new wxChoice(page, wxID_ANY);
        threshold_->Append(from_utf8(u8"1.5 × IQR（常用）"));
        threshold_->Append(from_utf8(u8"3 × IQR（宽松）"));
        threshold_->SetSelection(0);
        inspect_ = new wxButton(page, wxID_ANY, from_utf8(u8"在曲线中查看"));
        inspect_->SetToolTip(from_utf8(u8"打开选中异常值的原始采样及前后记录。"));
        inspect_->Disable();
        exclude_ = new wxCheckBox(page, wxID_ANY, from_utf8(u8"排除可疑行并重算"));
        exclude_->SetToolTip(from_utf8(u8"排除命中的整行，取消勾选即可恢复。"));
        controls->Add(label, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, spacing);
        controls->Add(threshold_, 0, wxALIGN_CENTER_VERTICAL);
        controls->AddStretchSpacer();
        controls->Add(inspect_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, spacing);
        controls->Add(exclude_, 0, wxALIGN_CENTER_VERTICAL);
        layout->Add(controls, 0, wxEXPAND | wxALL, spacing);

        quality_status_ = new wxStaticText(page, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                          wxDefaultSize, wxST_ELLIPSIZE_END);
        quality_status_->SetForegroundColour(ink);
        layout->Add(quality_status_, 0, wxEXPAND | wxLEFT | wxRIGHT, spacing);
        quality_ = make_grid(page);
        layout->Add(quality_, 1, wxEXPAND | wxALL, spacing);

        auto* note = new wxStaticText(page, wxID_ANY,
            from_utf8(u8"点击异常记录可查看原始采样上下文。时间列用于采样检查。"));
        note->SetForegroundColour(muted);
        layout->Add(note, 0, wxLEFT | wxRIGHT | wxBOTTOM, spacing);
        page->SetSizer(layout);
        threshold_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { update_quality(true); });
        exclude_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { update_quality(false); });
        inspect_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { inspect_quality_row(quality_->GetGridCursorRow()); });
        quality_->Bind(wxEVT_GRID_CELL_LEFT_CLICK, [this](wxGridEvent& event) {
            quality_->SetGridCursor(event.GetRow(), event.GetCol());
            inspect_quality_row(event.GetRow());
        });
        return page;
    }

    void open_csv(wxCommandEvent&)
    {
        wxFileDialog dialog(this, from_utf8(u8"选择 UTF-8 CSV 文件"), wxEmptyString, wxEmptyString,
                            from_utf8(u8"CSV 文件 (*.csv)|*.csv"), wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (dialog.ShowModal() != wxID_OK) {
            return;
        }

        const wxString source = dialog.GetPath();
        const bool skip_missing = skip_missing_->GetValue();
        load_data(wxFileName(source).GetFullName(), source, [&source, skip_missing] {
#ifdef _WIN32
            return data_analysis::read_csv(std::filesystem::path(source.ToStdWstring()), skip_missing);
#else
            return data_analysis::read_csv(std::filesystem::u8path(source.ToStdString(wxConvUTF8)), skip_missing);
#endif
        });
    }

    void load_demo()
    {
        const wxString label = from_utf8(u8"模拟遥测数据");
        load_data(label, label, [] {
            Dataset data{
                {u8"时间 (s)", u8"高度 (m)", u8"设备温度 (°C)", u8"电池电压 (V)"},
                {{0, 0, 23.0, 8.2}, {1, 9, 23.1, 8.1}, {2, 28, 23.3, 8.1}, {3, 54, 23.5, 8.0},
                 {4, 75, 23.7, 8.0}, {5, 91, 23.9, 8.0}, {6, 99, 24.0, 8.0}, {7, 102, 24.2, 7.9},
                 {8, 100, 24.2, 7.9}, {9, 93, 46.0, 7.9}, {10, 83, 24.3, 7.9}, {11, 73, 24.3, 7.9},
                 {12, 62, 24.3, 7.8}, {13, 52, 24.2, 7.8}, {14, 41, 24.2, 7.8}, {15, 30, 24.1, 7.8}},
                {}
            };
            return data_analysis::CsvReadResult{std::move(data), 0};
        });
    }

    double multiplier() const { return threshold_->GetSelection() == 1 ? 3.0 : 1.5; }

    template <typename LoadDataset>
    void load_data(const wxString& label, const wxString& source, LoadDataset load)
    {
        try {
            const wxBusyCursor busy;
            auto imported = load();
            auto data = std::make_shared<const Dataset>(std::move(imported.data));
            auto result = std::make_shared<const AnalysisResult>(data_analysis::analyze(*data));
            auto report = std::make_shared<const OutlierReport>(data_analysis::detect_outliers(*data, *result, multiplier()));

            source_data_ = std::move(data);
            source_result_ = std::move(result);
            report_ = std::move(report);
            missing_->SetLabel(wxString::Format("%zu", imported.missing_rows));
            source_->SetLabelText(wxString::Format(from_utf8(u8"%s · %zu 个字段"), label, source_data_->columns.size()));
            source_->SetToolTip(source);
            applied_threshold_ = threshold_->GetSelection();
            applied_exclude_ = false;
            display_view(source_data_, source_result_);
        } catch (const std::exception& error) {
            show_error(label, error);
        }
    }

    void update_quality(bool new_threshold)
    {
        if (!source_data_) {
            return;
        }
        try {
            const wxBusyCursor busy;
            auto report = report_;
            if (new_threshold) {
                report = std::make_shared<const OutlierReport>(
                    data_analysis::detect_outliers(*source_data_, *source_result_, multiplier()));
            }

            auto data = source_data_;
            auto result = source_result_;
            const bool exclude = exclude_->GetValue() && report->affected_rows > 0 &&
                                 report->affected_rows < source_data_->rows.size();
            if (exclude) {
                data = std::make_shared<const Dataset>(data_analysis::exclude_outlier_rows(*source_data_, *report));
                result = std::make_shared<const AnalysisResult>(data_analysis::analyze(*data));
            }

            applied_exclude_ = exclude;
            applied_threshold_ = threshold_->GetSelection();
            report_ = std::move(report);
            display_view(data, result);
        } catch (const std::exception& error) {
            threshold_->SetSelection(applied_threshold_);
            exclude_->SetValue(applied_exclude_);
            show_error(from_utf8(u8"更新异常值筛选"), error);
        }
    }

    void show_error(const wxString& label, const std::exception& error)
    {
        const auto details = from_utf8(error.what());
        const auto message = details.empty() ? from_utf8(u8"处理数据时发生错误。") : details;
        wxMessageBox(label + "\n\n" + message, from_utf8(u8"分析失败"), wxOK | wxICON_ERROR, this);
    }

    void inspect_quality_row(int row)
    {
        if (!source_data_ || !report_ || row < 0 || static_cast<std::size_t>(row) >= report_->points.size()) {
            return;
        }
        try {
            telemetry_->inspect_outlier(source_data_, report_->points[row]);
            tabs_->SetSelection(0);
        } catch (const std::exception& error) {
            show_error(from_utf8(u8"查看原始采样"), error);
        }
    }

    void display_view(const std::shared_ptr<const Dataset>& data,
                      const std::shared_ptr<const AnalysisResult>& result)
    {
        telemetry_->set_dataset(data, applied_exclude_ ? nullptr : report_);
        display_statistics(result);
        display_quality();
        analyzed_->SetLabel(wxString::Format("%zu / %zu", result->row_count, source_data_->rows.size()));
        flagged_->SetLabel(wxString::Format("%zu", report_->affected_rows));
        source_->GetParent()->GetParent()->Layout();
    }

    void display_quality()
    {
        auto table = std::make_unique<OutlierTable>(source_data_, report_);
        const wxGridUpdateLocker update(quality_);
        quality_->SetTable(table.release(), true);
        quality_->SetRowLabelSize(0);
        constexpr std::array<int, 5> widths = {105, 230, 150, 150, 150};
        for (int col = 0; col < quality_->GetNumberCols(); ++col) {
            quality_->SetColSize(col, FromDIP(widths[col]));
        }
        quality_->Scroll(0, 0);
        inspect_->Enable(!report_->points.empty());
        const auto available = source_data_->rows.size();
        exclude_->Enable(report_->affected_rows > 0 && report_->affected_rows < available);
        exclude_->SetValue(applied_exclude_);

        wxString status;
        if (available < 4) {
            status = from_utf8(u8"IQR 检查至少需要 4 条可用记录。");
        } else if (report_->points.empty()) {
            status = from_utf8(u8"当前阈值下没有可疑值。");
        } else {
            status = wxString::Format(from_utf8(u8"%zu 个可疑值，涉及 %zu 行"), report_->points.size(), report_->affected_rows);
            if (report_->affected_rows == available) {
                status += from_utf8(u8" · 每行均命中，保留当前数据");
            } else if (applied_exclude_) {
                status += from_utf8(u8" · 已按剩余记录重算曲线和统计");
            }
        }
        quality_status_->SetLabelText(status);
        quality_status_->SetToolTip(status);
        quality_status_->GetParent()->Layout();
    }

    void display_statistics(const std::shared_ptr<const AnalysisResult>& result)
    {
        auto summary_table = std::make_unique<SummaryTable>(result);
        auto pearson_table = std::make_unique<PearsonTable>(result);
        const wxGridUpdateLocker summary_update(summary_);
        const wxGridUpdateLocker pearson_update(pearson_);

        summary_->SetTable(summary_table.release(), true);
        summary_->SetRowLabelSize(0);
        summary_->SetColSize(0, FromDIP(154));
        for (int col = 1; col < summary_->GetNumberCols(); ++col) {
            summary_->SetColSize(col, FromDIP(108));
        }

        pearson_->SetTable(pearson_table.release(), true);
        int maximum_label_width = FromDIP(90);
        for (int col = 0; col < pearson_->GetNumberCols(); ++col) {
            const int label_width = pearson_->GetTextExtent(pearson_->GetColLabelValue(col)).x + FromDIP(24);
            const int width = std::clamp(label_width, FromDIP(90), FromDIP(220));
            pearson_->SetColSize(col, width);
            maximum_label_width = std::max(maximum_label_width, width);
        }
        pearson_->SetRowLabelSize(maximum_label_width);
        summary_->Scroll(0, 0);
        pearson_->Scroll(0, 0);
    }

    wxStaticText* source_ = nullptr;
    wxStaticText* analyzed_ = nullptr;
    wxStaticText* flagged_ = nullptr;
    wxStaticText* missing_ = nullptr;
    wxStaticText* quality_status_ = nullptr;
    wxCheckBox* skip_missing_ = nullptr;
    wxCheckBox* exclude_ = nullptr;
    wxButton* inspect_ = nullptr;
    wxChoice* threshold_ = nullptr;
    wxNotebook* tabs_ = nullptr;
    data_analysis::TelemetryPanel* telemetry_ = nullptr;
    wxGrid* quality_ = nullptr;
    wxGrid* summary_ = nullptr;
    wxGrid* pearson_ = nullptr;
    std::shared_ptr<const Dataset> source_data_;
    std::shared_ptr<const AnalysisResult> source_result_;
    std::shared_ptr<const OutlierReport> report_;
    int applied_threshold_ = 0;
    bool applied_exclude_ = false;
};

class AnalysisApp final : public wxApp {
public:
    bool OnInit() override
    {
        auto* frame = new AnalysisFrame;
        SetTopWindow(frame);
        frame->Show();
        return true;
    }
};

} // namespace

wxIMPLEMENT_APP(AnalysisApp);
