#pragma once

#include <wx/panel.h>

#include <memory>

class wxButton;
class wxChoice;
class wxListCtrl;
class wxStaticText;

namespace data_analysis {

struct Dataset;
struct Outlier;
struct OutlierReport;
class TelemetryPlot;

class TelemetryPanel final : public wxPanel {
public:
    explicit TelemetryPanel(wxWindow* parent);
    void set_dataset(std::shared_ptr<const Dataset> dataset,
                     std::shared_ptr<const OutlierReport> outliers = nullptr);
    void inspect_outlier(std::shared_ptr<const Dataset> source, const Outlier& point);

private:
    void hide_context();
    void update_plot();
    void update_sampling();

    std::shared_ptr<const Dataset> dataset_;
    std::shared_ptr<const OutlierReport> outliers_;
    wxPanel* filters_;
    wxChoice* x_choice_;
    wxChoice* y_choice_;
    wxStaticText* peak_;
    wxStaticText* legend_;
    wxStaticText* sampling_;
    wxButton* return_to_curve_;
    wxListCtrl* context_rows_;
    TelemetryPlot* plot_;
};

}  // namespace data_analysis
