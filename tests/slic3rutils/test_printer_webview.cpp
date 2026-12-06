#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <string>

#include <wx/string.h>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/GUI/PrinterWebView.hpp"

using namespace Slic3r::GUI;

TEST_CASE("A web page may open only http and https URLs in the browser", "[PrinterWebView]")
{
    const std::string url = GENERATE("http://printer.local/", "https://example.com/docs", "HTTPS://EXAMPLE.COM/");
    CAPTURE(url);
    CHECK(is_web_url(wxString::FromUTF8(url)));
}

TEST_CASE("A web page may not open files or other URL handlers", "[PrinterWebView]")
{
    const std::string url = GENERATE("file:///etc/passwd", "ms-msdt:/id PCWDiagnostic", "javascript:alert(1)", " http://printer.local/",
                                     "", "//printer.local/", "\\\\server\\share\\setup.exe");
    CAPTURE(url);
    CHECK_FALSE(is_web_url(wxString::FromUTF8(url)));
}

TEST_CASE("The API key script holds the key and the printer URL as string literals", "[PrinterWebView]")
{
    // A key with quotes and a backslash would end a hand-quoted literal and run the rest as script.
    const std::string script = PrinterWebView::api_key_script("http://qidi.local:7125", "k'e\"y\\").ToUTF8().data();
    CHECK(script.find(R"("k'e\"y\\")") != std::string::npos);
    CHECK(script.find(R"("http://qidi.local:7125")") != std::string::npos);
    CHECK(script.find("'%s'") == std::string::npos);
}
