#include "print_pdf.h"

#include <objbase.h>

#include "native_file_io.h"
#include "shell_win_internal.h"
#include "host_contract.h"

namespace xiaotu::win {
namespace {

class PrintToPdfCompleted final : public ICoreWebView2PrintToPdfCompletedHandler {
 public:
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == __uuidof(ICoreWebView2PrintToPdfCompletedHandler)) {
      *ppv = static_cast<ICoreWebView2PrintToPdfCompletedHandler*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(InterlockedIncrement(&ref_));
  }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG count = static_cast<ULONG>(InterlockedDecrement(&ref_));
    if (count == 0) delete this;
    return count;
  }
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT error_code, BOOL result) override {
    const char* code = SUCCEEDED(error_code) && result ? "ok" : "error";
    const nlohmann::json message = {{"event", "printPdf"}, {"code", code}};
    post_web_message_json(message.dump());
    return S_OK;
  }

 private:
  LONG ref_ = 1;
};

void report_print_error(const std::string& message) {
  const nlohmann::json error = {
      {"event", "printPdf"}, {"code", "error"}, {"message", message}};
  post_web_message_json(error.dump());
}

bool parse_paper(const nlohmann::json& paper, xiaotu::host::PaperSpec* spec,
                 bool* has_paper, std::string* failure_code) {
  *has_paper = paper.contains("width_mm") && paper["width_mm"].is_number() &&
               paper.contains("height_mm") && paper["height_mm"].is_number();
  if (!*has_paper) return true;
  const double margin_mm =
      paper.contains("margin_mm") && paper["margin_mm"].is_number()
          ? paper["margin_mm"].get<double>()
          : 0.0;
  const bool landscape = paper.value("landscape", false);
  xiaotu::host::PaperFailure failure;
  if (xiaotu::host::make_paper_spec(paper["width_mm"].get<double>(),
                                    paper["height_mm"].get<double>(), margin_mm, landscape,
                                    *spec, failure)) {
    return true;
  }
  if (failure_code) *failure_code = failure.code;
  return false;
}

void apply_paper(ICoreWebView2PrintSettings* settings,
                 const xiaotu::host::PaperSpec& spec) {
  // PaperSpec 用磅；WebView2 用英寸（1 in = 72 pt）。
  constexpr double kPtPerInch = 72.0;
  settings->put_PageWidth(spec.width_pt / kPtPerInch);
  settings->put_PageHeight(spec.height_pt / kPtPerInch);
  const double margin = spec.margin_pt / kPtPerInch;
  settings->put_MarginLeft(margin);
  settings->put_MarginRight(margin);
  settings->put_MarginTop(margin);
  settings->put_MarginBottom(margin);
}

}  // namespace

ICoreWebView2PrintSettings* make_print_settings(ICoreWebView2Environment* env,
                                                const nlohmann::json& paper,
                                                std::string* failure_code) {
  if (!env || !paper.is_object()) return nullptr;

  bool has_paper = false;
  xiaotu::host::PaperSpec spec;
  if (!parse_paper(paper, &spec, &has_paper, failure_code)) return nullptr;

  ICoreWebView2Environment6* env6 = nullptr;
  if (FAILED(env->QueryInterface(IID_PPV_ARGS(&env6))) || !env6) return nullptr;
  ICoreWebView2PrintSettings* settings = nullptr;
  const HRESULT hr = env6->CreatePrintSettings(&settings);
  env6->Release();
  if (FAILED(hr) || !settings) return nullptr;

  if (has_paper) apply_paper(settings, spec);
  // 前端传来的 paper 已按横纵向换算；fit-width 缩放由前端 CSS zoom 完成，
  // 这里固定 ScaleFactor=1.0，避免再缩一次。
  settings->put_ScaleFactor(1.0);
  settings->put_ShouldPrintHeaderAndFooter(FALSE);
  return settings;
}

void handle_print_pdf(ICoreWebView2* webview, ICoreWebView2Environment* env,
                      const nlohmann::json& message) {
  const std::string filename = message.value("filename", "导出.pdf");
  const DialogResult dialog = show_save_dialog(utf8_to_wide(filename));
  if (!dialog.ok) return;

  // QI 到 ICoreWebView2_7 才能调 PrintToPdf。
  ICoreWebView2_7* webview7 = nullptr;
  if (FAILED(webview->QueryInterface(IID_PPV_ARGS(&webview7)))) {
    report_print_error("no_wv7");
    return;
  }

  const nlohmann::json paper =
      message.contains("paper") && message["paper"].is_object()
          ? message["paper"]
          : nlohmann::json::object();
  std::string paper_error;
  ICoreWebView2PrintSettings* settings = make_print_settings(env, paper, &paper_error);
  if (!paper_error.empty()) {
    // 纸型参数非法：不生成尺寸错误的 PDF，直接把稳定错误码推回前端。
    report_print_error(paper_error);
    webview7->Release();
    return;
  }
  webview7->PrintToPdf(dialog.path.c_str(), settings, new PrintToPdfCompleted());
  if (settings) settings->Release();
  webview7->Release();
}

}  // namespace xiaotu::win
