#include "../include/MarkdownParser.h"
#include "../include/BiDiEngine.h"
#include "../include/SyntaxHighlighter.h"
#include "../include/HtmlExporter.h"
#include "../include/ThemeCatalog.h"
#include "../include/HeadingIds.h"
#include "../include/LinkPolicy.h"
#include "../include/PluginInterface.h"
#include <iostream>
#include <fstream>
#include <cassert>
#include <string>
#include <initializer_list>
#include <cstring>
#include "fixtures/headings.inc"

void TestNotificationAbi() {
    std::cout << "[TEST] Scintilla notification wire ABI..." << std::endl;
    SCNotification event{};
    const bool wide = sizeof(void*) == 8;
    const int inserted = SC_MOD_INSERTTEXT;
    std::memcpy(reinterpret_cast<unsigned char*>(&event) + (wide ? 40 : 24), &inserted, sizeof inserted);
    assert(event.modificationType == inserted);
    assert(offsetof(SCNotification, text) == (wide ? 48 : 28));
    assert(offsetof(SCNotification, length) == (wide ? 56 : 32));
    assert(offsetof(SCNotification, linesAdded) == (wide ? 64 : 36));
    assert(offsetof(SCNotification, line) == (wide ? 96 : 52));
    assert(offsetof(SCNotification, annotationLinesAdded) == (wide ? 136 : 84));
    assert(sizeof(SCNotification) == (wide ? 160 : 100));
    std::cout << "  -> Notification ABI PASS" << std::endl;
}

void TestHeadingIds() {
    std::cout << "[TEST] Shared Unicode heading IDs..." << std::endl;
    for (const auto& fixture : kHeadingCases) {
        std::set<std::wstring> used;
        for (const auto* reserved : fixture.reserved) used.emplace(reserved);
        auto expected = fixture.expected.begin();
        assert(fixture.headings.size() == fixture.expected.size());
        for (const auto* heading : fixture.headings) {
            auto actual = MakeHeadingId(heading, used);
            if (actual != *expected) std::wcerr << L"Heading case failed: " << fixture.name << L" => " << actual << std::endl;
            assert(actual == *expected++);
        }
    }
    std::cout << "  -> Shared Heading IDs PASS" << std::endl;
}

void TestBiDiEngine() {
    std::cout << "[TEST] BiDiEngine..." << std::endl;

    // 0. Document language by script; markup and code do not outvote the prose
    assert(BiDiEngine::DocumentLanguage("") == "en");
    assert(BiDiEngine::DocumentLanguage("# Hello world") == "en");
    assert(BiDiEngine::DocumentLanguage("<p class=\"lead\">Привет, мир</p>") == "ru");
    assert(BiDiEngine::DocumentLanguage("# План работ\n\nНужно `npm test` запустить") == "ru");
    assert(BiDiEngine::DocumentLanguage("سلام دنیا، گفتگو") == "fa");
    assert(BiDiEngine::DocumentLanguage("مرحبا بالعالم") == "ar");
    assert(BiDiEngine::DocumentLanguage("שלום עולם") == "he");
    assert(BiDiEngine::DocumentLanguage("Если a < b, то всё хорошо") == "ru"); // a bare '<' is text, not markup
    assert(BiDiEngine::DocumentLanguage(std::string(70000, 'a') + "яяя") == "en"); // only the start is read

    // 1. RTL char detection
    assert(BiDiEngine::IsRTLChar(0x06AF)); // گ
    assert(BiDiEngine::IsRTLChar(0x0686)); // چ
    assert(BiDiEngine::IsRTLChar(0x067E)); // پ
    assert(BiDiEngine::IsRTLChar(0x0698)); // ژ
    assert(BiDiEngine::IsRTLChar(0x06CC)); // ی
    assert(!BiDiEngine::IsRTLChar(L'A'));
    assert(!BiDiEngine::IsRTLChar(L'1'));

    // 2. Strong direction detection
    std::wstring persianSentence = L"این یک متن فارسی است";
    assert(BiDiEngine::IsParagraphRTL(persianSentence));

    std::wstring englishSentence = L"This is an English sentence.";
    assert(!BiDiEngine::IsParagraphRTL(englishSentence));

    // 3. Mixed direction - first strong character
    std::wstring mixedRtl = L"  سلام Hello";
    assert(BiDiEngine::IsParagraphRTL(mixedRtl));

    std::wstring mixedLtr = L"  Hello سلام";
    assert(!BiDiEngine::IsParagraphRTL(mixedLtr));

    // 4. Persian normalization
    std::wstring arabicText = L"يك كمك"; // With Arabic Kaf (0x0643) and Arabic Yeh (0x064A)
    std::wstring normalized = BiDiEngine::NormalizePersianGlyphs(arabicText);
    assert(normalized.find(0x064A) == std::wstring::npos);
    assert(normalized.find(0x0643) == std::wstring::npos);
    assert(normalized.find(0x06CC) != std::wstring::npos); // Persian Yeh
    assert(normalized.find(0x06A9) != std::wstring::npos); // Persian Kaf

    // 5. UTF conversions
    std::string utf8Str = "سلام دنیا Hello World";
    std::wstring wideStr = BiDiEngine::Utf8ToWide(utf8Str);
    assert(!wideStr.empty());
    std::string backToUtf8 = BiDiEngine::WideToUtf8(wideStr);
    assert(backToUtf8 == utf8Str);

    // 6. Persian digit conversion & number parsing
    assert(BiDiEngine::ToPersianDigits(123) == L"۱۲۳");
    assert(BiDiEngine::ToPersianDigits(0) == L"۰");
    int parsedNum = 0;
    size_t consumed = 0;
    assert(BiDiEngine::ParseNumber(L"۴۵۶", 0, parsedNum, consumed));
    assert(parsedNum == 456 && consumed == 3);

    // 7. Kelk Unicode script classification (RTL & LTR)
    assert(BiDiEngine::IsRTLChar(0x05D0)); // Hebrew Alef
    assert(BiDiEngine::IsRTLChar(0x0710)); // Syriac
    assert(BiDiEngine::IsRTLChar(0x0780)); // Thaana
    assert(BiDiEngine::IsRTLChar(0x0800)); // Samaritan
    assert(BiDiEngine::IsRTLChar(0x0840)); // Mandaic
    assert(BiDiEngine::IsLTRChar(L'A'));   // Latin
    assert(BiDiEngine::IsLTRChar(0x0391)); // Greek Alpha
    assert(BiDiEngine::IsLTRChar(0x0410)); // Cyrillic A
    assert(BiDiEngine::IsLTRChar(0x0531)); // Armenian
    assert(BiDiEngine::IsLTRChar(0x10A0)); // Georgian
    assert(!BiDiEngine::IsLTRChar(0x0627)); // Arabic is not LTR
    assert(!BiDiEngine::IsRTLChar(L'Z'));   // Latin is not RTL

    // 8. Base64 Encode / Decode round-trip (Kelk file transfers)
    assert(BiDiEngine::Base64Encode(std::vector<uint8_t>{}).empty());
    assert(BiDiEngine::Base64Decode("").empty());

    std::vector<uint8_t> data1 = {'A'};
    assert(BiDiEngine::Base64Encode(data1) == "QQ==");
    assert(BiDiEngine::Base64Decode("QQ==") == data1);

    std::vector<uint8_t> data2 = {'A', 'B'};
    assert(BiDiEngine::Base64Encode(data2) == "QUI=");
    assert(BiDiEngine::Base64Decode("QUI=") == data2);

    std::vector<uint8_t> data3 = {'A', 'B', 'C'};
    assert(BiDiEngine::Base64Encode(data3) == "QUJD");
    assert(BiDiEngine::Base64Decode("QUJD") == data3);

    std::vector<uint8_t> binData;
    for (int i = 0; i < 256; ++i) binData.push_back(static_cast<uint8_t>(i));
    std::string b64 = BiDiEngine::Base64Encode(binData);
    assert(!b64.empty());
    std::vector<uint8_t> decodedData = BiDiEngine::Base64Decode(b64);
    assert(decodedData == binData);

    std::string testUtf8WithZwnj = "متن فارسی با نیم‌فاصله و فرمول $E = mc^2$ و نقل‌قول: \"تست\"";
    std::vector<uint8_t> utf8Bytes(testUtf8WithZwnj.begin(), testUtf8WithZwnj.end());
    std::string b64Utf8 = BiDiEngine::Base64Encode(utf8Bytes);
    std::vector<uint8_t> decodedUtf8 = BiDiEngine::Base64Decode(b64Utf8);
    std::string roundtripUtf8(decodedUtf8.begin(), decodedUtf8.end());
    assert(roundtripUtf8 == testUtf8WithZwnj);

    std::cout << "  -> BiDiEngine PASS" << std::endl;
}

void TestMarkdownParser() {
    std::cout << "[TEST] MarkdownParser..." << std::endl;

    std::wstring md =
        L"# Heading 1\n"
        L"## Heading 2\n"
        L"A simple paragraph with **bold** and *italic* and ==highlight== and `code`.\n"
        L"\n"
        L"- Item 1\n"
        L"- [ ] Incomplete task\n"
        L"- [x] Completed task\n"
        L"\n"
        L"۱. مورد اول فارسی\n"
        L"۲. مورد دوم فارسی\n"
        L"\n"
        L"```cpp\n"
        L"int main() {\n"
        L"    return 0;\n"
        L"}\n"
        L"```\n"
        L"\n"
        L"| Col 1 | Col 2 |\n"
        L"|:------|:-----:|\n"
        L"| Val A | Val B |\n"
        L"\n"
        L"> [!NOTE]\n"
        L"> This is an English note alert.\n"
        L"\n"
        L"> [!هشدار]\n"
        L"> این یک هشدار مهم به زبان فارسی است.\n"
        L"\n"
        L"> This is a classic blockquote\n"
        L"\n"
        L"---\n";

    MarkdownDocument doc = MarkdownParser::Parse(md);
    assert(!doc.blocks.empty());

    // Check headings
    assert(doc.blocks[0].type == MarkdownBlockType::Header1);
    assert(doc.blocks[0].rawText == L"Heading 1");
    assert(doc.blocks[1].type == MarkdownBlockType::Header2);
    assert(doc.blocks[1].rawText == L"Heading 2");

    // Check paragraph inlines
    assert(doc.blocks[2].type == MarkdownBlockType::Paragraph);
    bool hasBold = false, hasItalic = false, hasCode = false, hasHighlight = false;
    for (const auto& span : doc.blocks[2].inlines) {
        if (span.type == InlineStyleType::Bold && span.text == L"bold") hasBold = true;
        if (span.type == InlineStyleType::Italic && span.text == L"italic") hasItalic = true;
        if (span.type == InlineStyleType::Highlight && span.text == L"highlight") hasHighlight = true;
        if (span.type == InlineStyleType::InlineCode && span.text == L"code") hasCode = true;
    }
    assert(hasBold);
    assert(hasItalic);
    assert(hasHighlight);
    assert(hasCode);

    // Check list items
    assert(doc.blocks[3].type == MarkdownBlockType::UnorderedListItem);
    assert(doc.blocks[4].type == MarkdownBlockType::TaskListItem && !doc.blocks[4].isTaskChecked);
    assert(doc.blocks[5].type == MarkdownBlockType::TaskListItem && doc.blocks[5].isTaskChecked);

    // Check Persian ordered list
    assert(doc.blocks[6].type == MarkdownBlockType::OrderedListItem);
    assert(doc.blocks[6].listIndex == 1);
    assert(doc.blocks[6].isRTL);
    assert(doc.blocks[7].type == MarkdownBlockType::OrderedListItem);
    assert(doc.blocks[7].listIndex == 2);
    assert(doc.blocks[7].isRTL);

    // Check code block
    assert(doc.blocks[8].type == MarkdownBlockType::CodeBlock);
    assert(doc.blocks[8].codeLanguage == L"cpp");
    assert(doc.blocks[8].codeLines.size() == 3);

    // Check table
    assert(doc.blocks[9].type == MarkdownBlockType::Table);
    assert(doc.blocks[9].table.alignments.size() == 2);
    assert(doc.blocks[9].table.rows.size() == 2);

    // Check Alerts (English & Persian)
    assert(doc.blocks[10].type == MarkdownBlockType::AlertCallout);
    assert(doc.blocks[10].alertType == AlertType::Note);

    assert(doc.blocks[11].type == MarkdownBlockType::AlertCallout);
    assert(doc.blocks[11].alertType == AlertType::Warning);
    assert(doc.blocks[11].isRTL);

    // Cyrillic markers match in any letter case (towlower would not fold them in the C locale)
    MarkdownDocument russian = MarkdownParser::Parse(L"> [!важно]\n> Текст\n");
    assert(!russian.blocks.empty() && russian.blocks[0].type == MarkdownBlockType::AlertCallout);
    assert(russian.blocks[0].alertType == AlertType::Important && russian.blocks[0].alertTitle == L"Важно");

    // Check regular blockquote & HR
    assert(doc.blocks[12].type == MarkdownBlockType::Blockquote);
    assert(doc.blocks[13].type == MarkdownBlockType::HorizontalRule);

    std::cout << "  -> MarkdownParser PASS" << std::endl;
}

void TestSyntaxHighlighter() {
    std::cout << "[TEST] SyntaxHighlighter..." << std::endl;

    std::wstring cppCode = L"const int count = 42; // Answer";
    auto tokens = SyntaxHighlighter::Tokenize(cppCode, L"cpp");
    assert(!tokens.empty());

    bool foundKeyword = false;
    bool foundType = false;
    bool foundNumber = false;
    bool foundComment = false;

    for (const auto& t : tokens) {
        if (t.type == HighlightTokenType::Keyword) foundKeyword = true;
        if (t.type == HighlightTokenType::Type) foundType = true;
        if (t.type == HighlightTokenType::Number) foundNumber = true;
        if (t.type == HighlightTokenType::Comment) foundComment = true;
    }
    assert(foundKeyword);
    assert(foundType);
    assert(foundNumber);
    assert(foundComment);

    // Bash / shell tokens
    std::wstring shCode = L"sudo chmod 0755 /usr/local/bin/app_server # Make executable";
    auto shTokens = SyntaxHighlighter::Tokenize(shCode, L"bash");
    assert(!shTokens.empty());
    bool foundShKw = false, foundShNum = false, foundShComment = false;
    for (const auto& t : shTokens) {
        if (t.type == HighlightTokenType::Keyword) foundShKw = true;
        if (t.type == HighlightTokenType::Number) foundShNum = true;
        if (t.type == HighlightTokenType::Comment) foundShComment = true;
    }
    // Ensure 'local' in '/usr/local/bin/app_server' is NOT treated as a bash keyword
    for (const auto& t : shTokens) {
        std::wstring tokStr = shCode.substr(t.start, t.length);
        assert(tokStr != L"local");
    }

    // Test Persian and Arabic digits in code blocks (ensuring zero hang/infinite loop)
    std::wstring faNumCode = L"تنظیمات با موفقیت اعمال شد و پکت لاس تا ۴۰٪ مهار گردید.";
    auto faTokens = SyntaxHighlighter::Tokenize(faNumCode, L"text");
    assert(faTokens.empty()); // Language "text" shouldn't tokenize keywords

    auto faTokensCpp = SyntaxHighlighter::Tokenize(faNumCode, L"cpp");
    assert(!faTokensCpp.empty()); // Digits 40 should be tokenized without hanging!
    assert(faTokensCpp[0].type == HighlightTokenType::Number);

    std::cout << "  -> SyntaxHighlighter PASS" << std::endl;
}

void TestHtmlExporter() {
    std::cout << "[TEST] HtmlExporter..." << std::endl;

    std::wstring md =
        L"# Title\n\n"
        L"Persian: سلام دنیا\n\n"
        L"- فایل پیکربندی: `/etc/system/config.yaml`\n\n"
        L"فایل اجرایی باید در `/usr/local/bin/app_server` قرار گیرد.\n\n"
        L"Inline math: $a^2 + b^2 = c^2$ فرمول ریاضی\n\n"
        L"```text\n"
        L"/etc/ssl/certs/server.crt\n"
        L"/etc/ssl/private/server.key\n"
        L"```\n\n"
        L"```bash\n"
        L"chown root:root /usr/local/bin/app_server\n"
        L"chmod 0755 /usr/local/bin/app_server\n"
        L"```\n\n"
        L"> [!NOTE]\n"
        L"> Alert test\n\n"
        L"$$E = mc^2$$\n\n"
        L"```mermaid\n"
        L"graph TD\n"
        L"node-a[Step 1] --> node-b(Step 2)\n"
        L"```\n";

    MarkdownDocument doc = MarkdownParser::Parse(md);
    std::wstring html = HtmlExporter::ExportToHtml(doc, L"Test Title", PreviewTheme::Dark);

    assert(!html.empty());
    assert(html.find(L"<!DOCTYPE html>") != std::wstring::npos);
    assert(html.find(L"<title>Test Title</title>") != std::wstring::npos);
    assert(html.find(L"dir=\"rtl\"") != std::wstring::npos);
    assert(html.find(L"<ul") != std::wstring::npos);
    assert(html.find(L"</ul>") != std::wstring::npos);
    assert(html.find(L"alert-callout") != std::wstring::npos);

    // Shared files keep only safe link and image schemes (the same rule the preview's link router uses)
    {
        assert(LinkScheme(L"JavaScript:alert(1)") == L"javascript" && LinkScheme(L" \x01java\tscript:x") == L"javascript");
        assert(LinkScheme(L"C:\\docs\\x.md").empty() && LinkScheme(L"page.md?a=b:c").empty() && LinkScheme(L"#anchor").empty());
        assert(LinkScheme(L"mailto:a@b.c") == L"mailto" && IsSafeLinkScheme(L"https") && !IsSafeLinkScheme(L"data") && IsSafeImageScheme(L"data"));
        std::wstring shared = HtmlExporter::ExportToHtml(MarkdownParser::Parse(
            L"[bad](javascript:alert) [ok](https://example.com) ![pic](vbscript:x) [rel](notes.md)\n"), L"Links", PreviewTheme::Light);
        assert(shared.find(L"javascript:alert") == std::wstring::npos && shared.find(L"vbscript:") == std::wstring::npos);
        assert(shared.find(L"href=\"https://example.com\"") != std::wstring::npos && shared.find(L"href=\"notes.md\"") != std::wstring::npos);
        assert(shared.find(L">bad<") == std::wstring::npos && shared.find(L"bad") != std::wstring::npos);
    }

    // Export of the reader's rendered body: document pictures embedded, unsafe paths kept relative, no scripts
    {
        wchar_t temp[MAX_PATH] = {}, folder[MAX_PATH] = {};
        assert(GetTempPathW(MAX_PATH, temp) && GetTempFileNameW(temp, L"Npe", 0, folder) && DeleteFileW(folder) && CreateDirectoryW(folder, nullptr));
        const std::wstring picture = std::wstring(folder) + L"\\" + L"\x0434\x043e\x0442 a.png"; // "дот a.png"
        HANDLE file = CreateFileW(picture.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
        DWORD written = 0;
        assert(file != INVALID_HANDLE_VALUE && WriteFile(file, "PNGDATA", 7, &written, nullptr) && written == 7);
        CloseHandle(file);
        const std::string token = HtmlExporter::DocumentFolderToken(folder) + "/", host = kDocumentHostUrlUtf8 + token;
        const std::string body = std::string("<p><img src=\"") + host + "%D0%B4%D0%BE%D1%82%20a.png\" alt=\"x\">"
            "<img src=\"" + host + "..%2Fsecret.png\"><img src=\"" + host + "missing.png\"></p>";
        const std::string embedded = HtmlExporter::EmbedDocumentImages(body, folder);
        assert(embedded.find("src=\"data:image/png;base64,UE5HREFUQQ==\"") != std::string::npos);
        assert(embedded.find("src=\"../secret.png\"") != std::string::npos && embedded.find("src=\"missing.png\"") != std::string::npos);
        // a kept path keeps '#' encoded, so it names the file rather than a fragment
        assert(HtmlExporter::EmbedDocumentImages("<img src=\"" + host + "a%23b.png\">", folder).find("src=\"a%23b.png\"") != std::string::npos);
        assert(embedded.find(kDocumentHostUrlUtf8) == std::string::npos);
        // the same rules for what the reader serves to <img>: a cache-busting query is ignored, nothing outside the
        // folder, no other file types
        const auto served = HtmlExporter::ReadDocumentImage(folder, token + "%D0%B4%D0%BE%D1%82%20a.png?retry=1");
        assert(served && served->bytes == "PNGDATA" && std::string(served->mime) == "image/png");
        // another folder's URL (a cached picture of the same name) is not served from this folder
        assert(!HtmlExporter::ReadDocumentImage(folder, "00000000/%D0%B4%D0%BE%D1%82%20a.png"));
        assert(!HtmlExporter::ReadDocumentImage(folder, token + "..%2Fsecret.png") && !HtmlExporter::ReadDocumentImage(folder, token + "C:%5Cwindows%5Cwin.ini"));
        assert(!HtmlExporter::ReadDocumentImage(folder, token + "notes.md") && !HtmlExporter::ReadDocumentImage(L"", token + "x.png"));
        // devices, trailing dots/spaces, streams and NUL are refused by name; "x%00.png" would open the file "x"
        const std::wstring plain = std::wstring(folder) + L"\\x";
        HANDLE plainFile = CreateFileW(plain.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
        assert(plainFile != INVALID_HANDLE_VALUE && WriteFile(plainFile, "TEXT", 4, &written, nullptr));
        CloseHandle(plainFile);
        for (const char* bad : {"COM1.png", "img/con.png", "CON%20.png", "LPT%C2%B9.png", "nul", "a.png.", "dir%20/a.png", "a.png%3Ax", "x%00.png", "a//b.png"})
            assert(!HtmlExporter::ReadDocumentImage(folder, token + bad));
        DeleteFileW(plain.c_str());
        const std::string page = HtmlExporter::WrapDocument(embedded, "", L"T", PreviewTheme::Light, 0, L"", false);
        assert(page.find("<script") == std::string::npos && page.find("UE5HREFUQQ==") != std::string::npos);
        assert(page.find("<html lang=\"en\"") != std::string::npos);
        // a link inside the folder to a file outside it is not shared (skipped where links cannot be created)
        const std::wstring outside = std::wstring(folder) + L".secret.png", link = std::wstring(folder) + L"\\link.png";
        HANDLE secret = CreateFileW(outside.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        assert(secret != INVALID_HANDLE_VALUE && WriteFile(secret, "SECRET", 6, &written, nullptr));
        CloseHandle(secret);
        constexpr DWORD kUnprivilegedLink = 0x2; // SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE, absent from some MinGW headers
        if (CreateSymbolicLinkW(link.c_str(), outside.c_str(), kUnprivilegedLink)) {
            const std::string linked = HtmlExporter::EmbedDocumentImages(std::string("<img src=\"") + host + "link.png\">", folder);
            assert(linked.find("U0VDUkVU") == std::string::npos && linked.find("src=\"link.png\"") != std::string::npos);
            DeleteFileW(link.c_str());
        } else std::cout << "  (symbolic links unavailable: link check skipped)" << std::endl;
        DeleteFileW(outside.c_str());
        assert(HtmlExporter::WrapDocument("<p>Привет</p>", "", L"T", PreviewTheme::Light, 0, L"", false).find("<html lang=\"ru\"") != std::string::npos);
        DeleteFileW(picture.c_str());
        RemoveDirectoryW(folder);
    }

    // Nested lists stay nested, ordered lists keep their first number, long documents get a contents list
    {
        std::wstring lists = HtmlExporter::ExportToHtml(MarkdownParser::Parse(
            L"# A\n\n## B\n\n## C\n\n5. five\n6. six\n   - child\n   - child 2\n7. seven\n\nafter\n"), L"Lists", PreviewTheme::Light);
        auto squeeze = [](std::wstring text) { std::erase_if(text, [](wchar_t c) { return c == L'\n'; }); return text; };
        std::wstring flat = squeeze(lists);
        assert(flat.find(L"<ol start=\"5\">") != std::wstring::npos);
        size_t six = flat.find(L">six"), child = flat.find(L"<ul>", six), closeSix = flat.find(L"</li>", six);
        assert(six != std::wstring::npos && child != std::wstring::npos && child < closeSix);
        assert(flat.find(L"</ul></li>  <li") != std::wstring::npos);
        assert(flat.find(L"seven</li></ol><p") != std::wstring::npos);
        assert(lists.find(L"<nav class=\"export-toc\"") != std::wstring::npos);
        std::wstring shortDoc = HtmlExporter::ExportToHtml(MarkdownParser::Parse(L"# Only\n\n- a\n"), L"Short", PreviewTheme::Light);
        assert(shortDoc.find(L"export-toc\"") == std::wstring::npos);
        assert(squeeze(shortDoc).find(L"<ul>  <li") != std::wstring::npos && squeeze(shortDoc).find(L"a</li></ul>") != std::wstring::npos);
    }

    // 1. Verify BiDi isolated inline code
    assert(html.find(L"<code class=\"inline-code\" dir=\"ltr\"><bdi dir=\"ltr\">/etc/system/config.yaml</bdi></code>") != std::wstring::npos);
    assert(html.find(L"<code class=\"inline-code\" dir=\"ltr\"><bdi dir=\"ltr\">/usr/local/bin/app_server</bdi></code>") != std::wstring::npos);
    assert(html.find(L"katex-inline") != std::wstring::npos);
    assert(html.find(L"data-tex=\"a^2 + b^2 = c^2\"") != std::wstring::npos);
    assert(html.find(L"node-a[Step 1]") != std::wstring::npos);
    assert(html.find(L"node-b(Step 2)") != std::wstring::npos);

    // 2. Verify code block text is intact and NOT blank
    assert(html.find(L"/etc/ssl/certs/server.crt") != std::wstring::npos);
    assert(html.find(L"/etc/ssl/private/server.key") != std::wstring::npos);
    assert(html.find(L"chown") != std::wstring::npos);
    assert(html.find(L"chmod") != std::wstring::npos);

    // Verify code block does NOT have nested <!DOCTYPE html> inside <pre><code>
    size_t prePos = html.find(L"<pre><code>");
    assert(prePos != std::wstring::npos);
    size_t codeEndPos = html.find(L"</code></pre>", prePos);
    assert(codeEndPos != std::wstring::npos);
    std::wstring preCodeContent = html.substr(prePos, codeEndPos - prePos);
    assert(preCodeContent.find(L"<!DOCTYPE") == std::wstring::npos);
    assert(preCodeContent.find(L"<floating-toolbar") == std::wstring::npos);

    // 3. Test lightweight GeneratePreviewHtml & PreviewComponents
    std::string previewHtml = HtmlExporter::GeneratePreviewHtml(doc, L"Preview Title", PreviewTheme::Dark, 1.0f, true);
    assert(!previewHtml.empty());
    assert(previewHtml.find("reader-wrap") != std::string::npos);
    assert(previewHtml.find("class=\"doc\"") != std::string::npos);
    assert(previewHtml.find("katex-inline") != std::string::npos);
    assert(previewHtml.find("mermaid") != std::string::npos);

    // 4. Verify 100% offline / zero network links (no external CDNs or external fonts)
    assert(previewHtml.find("fonts.googleapis.com") == std::string::npos);
    assert(previewHtml.find("fonts.gstatic.com") == std::string::npos);
    assert(previewHtml.find("cdn.jsdelivr.net") == std::string::npos);
    assert(previewHtml.find("http://") == std::string::npos);
    assert(previewHtml.find("https://cdn.") == std::string::npos);

    // 5. Verify lightweight bundle size (strictly < 700 KB, no 3.5 MB bloat)
    assert(previewHtml.size() < 700000);

    // 6. Test GeneratePreviewComponents for instant in-place DOM updates
    auto components = HtmlExporter::GeneratePreviewComponents(doc, L"Preview Title", PreviewTheme::Dark, 1.0f, true);
    assert(!components.fullHtml.empty());
    assert(!components.bodyHtml.empty());
    assert(!components.tocHtml.empty());
    assert(components.bodyHtml.find("<!DOCTYPE") == std::string::npos);
    assert(components.bodyHtml.find("/etc/ssl/certs/server.crt") != std::string::npos);

    std::cout << "  -> HtmlExporter PASS" << std::endl;
}

void TestPersianDocument() {
    std::cout << "[TEST] Persian / RTL Document (sample_persian.md)..." << std::endl;
    std::ifstream f("tests/fixtures/sample_persian.md", std::ios::binary);
    if (!f.is_open()) f.open("fixtures/sample_persian.md", std::ios::binary);
    if (!f.is_open()) {
        std::cerr << "  [FAIL] Fixture file sample_persian.md not found!" << std::endl;
        assert(false);
    }
    std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::wstring wide = BiDiEngine::Utf8ToWide(bytes);
    assert(!wide.empty());

    MarkdownDocument doc = MarkdownParser::Parse(wide);
    assert(doc.blocks.size() > 0);

    auto comp = HtmlExporter::GeneratePreviewComponents(doc, L"sample_persian.md", PreviewTheme::Dark, 1.0f, true);
    assert(!comp.bodyHtml.empty());
    assert(comp.bodyHtml.find("class=\"alert-callout") != std::string::npos);
    assert(comp.bodyHtml.find("table") != std::string::npos);
    assert(comp.bodyHtml.find("class=\"code-line\" dir=\"rtl\"") != std::string::npos);
    assert(comp.bodyHtml.find("class=\"code-line\" dir=\"ltr\"") != std::string::npos);

    std::cout << "  -> Persian / RTL Document PASS" << std::endl;
}

void TestAdvancedDocument() {
    std::cout << "[TEST] Advanced Features (sample_english.md)..." << std::endl;
    std::ifstream f("tests/fixtures/sample_english.md", std::ios::binary);
    if (!f.is_open()) f.open("fixtures/sample_english.md", std::ios::binary);
    if (!f.is_open()) {
        std::cerr << "  [FAIL] Fixture file sample_english.md not found!" << std::endl;
        assert(false);
    }
    std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::wstring wide = BiDiEngine::Utf8ToWide(bytes);
    assert(!wide.empty());

    MarkdownDocument doc = MarkdownParser::Parse(wide);
    assert(doc.blocks.size() >= 10);

    auto comp = HtmlExporter::GeneratePreviewComponents(doc, L"sample_english.md", PreviewTheme::Dark, 1.0f, true);
    assert(!comp.bodyHtml.empty());
    assert(!comp.tocHtml.empty());
    assert(!comp.fullHtml.empty());

    // Verify task lists
    assert(comp.bodyHtml.find("class=\"task-checkbox\"") != std::string::npos);

    // Verify Mermaid diagram block is generated
    assert(comp.bodyHtml.find("class=\"mermaid\"") != std::string::npos);

    // Verify math expression
    assert(comp.bodyHtml.find("katex-inline") != std::string::npos);

    std::cout << "  -> Advanced Features PASS" << std::endl;
}

void TestParserEdgeCases() {
    std::cout << "[TEST] Parser Edge Cases & Bug Fixes..." << std::endl;

    // 1. Currency should NOT be parsed as inline math
    std::wstring currencyText = L"It costs $50 and the discount is $20 for students.";
    MarkdownDocument docCurrency = MarkdownParser::Parse(currencyText);
    assert(docCurrency.blocks.size() == 1);
    for (const auto& span : docCurrency.blocks[0].inlines) {
        assert(span.type != InlineStyleType::InlineMath);
    }

    // 2. Real math with proper non-digit delimiter
    std::wstring mathText = L"Formula is $x + y = z$ in algebra.";
    MarkdownDocument docMath = MarkdownParser::Parse(mathText);
    bool foundMath = false;
    for (const auto& span : docMath.blocks[0].inlines) {
        if (span.type == InlineStyleType::InlineMath && span.text == L"x + y = z") {
            foundMath = true;
        }
    }
    assert(foundMath);

    // 3. snake_case underscores should NOT be parsed as italic
    std::wstring snakeText = L"Variable my_cool_variable_name is fine.";
    MarkdownDocument docSnake = MarkdownParser::Parse(snakeText);
    assert(docSnake.blocks.size() == 1);
    for (const auto& span : docSnake.blocks[0].inlines) {
        assert(span.type != InlineStyleType::Italic);
    }

    // 4. Emphasis requires non-whitespace bounds
    std::wstring spaceAsterisk = L"This is * not italic * here.";
    MarkdownDocument docSpace = MarkdownParser::Parse(spaceAsterisk);
    for (const auto& span : docSpace.blocks[0].inlines) {
        assert(span.type != InlineStyleType::Italic);
    }

    // 5. Multi-backtick inline code
    std::wstring multiBacktick = L"Use `` `inline code` `` inside.";
    MarkdownDocument docBacktick = MarkdownParser::Parse(multiBacktick);
    bool foundMultiCode = false;
    for (const auto& span : docBacktick.blocks[0].inlines) {
        if (span.type == InlineStyleType::InlineCode && span.text == L"`inline code`") {
            foundMultiCode = true;
        }
    }
    assert(foundMultiCode);

    // 6. Autolink URL
    std::wstring urlText = L"Check https://github.com/theneet0/NppMarkdownNext now.";
    MarkdownDocument docUrl = MarkdownParser::Parse(urlText);
    bool foundUrl = false;
    for (const auto& span : docUrl.blocks[0].inlines) {
        if (span.type == InlineStyleType::Link && span.extra == L"https://github.com/theneet0/NppMarkdownNext") {
            foundUrl = true;
        }
    }
    assert(foundUrl);

    // 7. Display math block ($$)
    std::wstring dispMath = L"$$\n\\sum_{i=1}^n i = \\frac{n(n+1)}{2}\n$$";
    MarkdownDocument docDispMath = MarkdownParser::Parse(dispMath);
    assert(docDispMath.blocks.size() == 1);
    assert(docDispMath.blocks[0].type == MarkdownBlockType::CodeBlock);
    assert(docDispMath.blocks[0].codeLanguage == L"math");

    // 8. Table cell with pipe inside code
    std::wstring tableMd =
        L"| Command | Description |\n"
        L"|---|---|\n"
        L"| `cat | grep` | Pipe command |\n";
    MarkdownDocument docTable = MarkdownParser::Parse(tableMd);
    assert(docTable.blocks.size() == 1);
    assert(docTable.blocks[0].type == MarkdownBlockType::Table);
    assert(docTable.blocks[0].table.rows.size() == 2);
    assert(docTable.blocks[0].table.rows[1].cells.size() == 2);
    bool foundPipeInCode = false;
    for (const auto& span : docTable.blocks[0].table.rows[1].cells[0].spans) {
        if (span.type == InlineStyleType::InlineCode && span.text == L"cat | grep") {
            foundPipeInCode = true;
        }
    }
    assert(foundPipeInCode);

    // 9. InlinesToPlainText strips markdown tags
    std::vector<MarkdownSpan> spans = {
        {InlineStyleType::Normal, L"Hello ", L""},
        {InlineStyleType::Bold, L"World", L""},
        {InlineStyleType::Link, L"Click Here", L"https://example.com"}
    };
    std::wstring plain = HtmlExporter::InlinesToPlainText(spans);
    assert(plain == L"Hello WorldClick Here");

    // 10. Preview components have jumpToSource and dblclick listener
    std::string previewHtml = HtmlExporter::GeneratePreviewHtml(docTable, L"Title", PreviewTheme::Light);
    assert(previewHtml.find("jumpToSource") != std::string::npos);
    assert(previewHtml.find("dblclick") != std::string::npos);

    // 11. Mixed currency and math on the exact same line
    std::wstring mixedText = L"Costs $50, tax is $10, but formula is $x + y = z$ in math.";
    MarkdownDocument docMixed = MarkdownParser::Parse(mixedText);
    assert(docMixed.blocks.size() == 1);
    int mathCount = 0;
    for (const auto& span : docMixed.blocks[0].inlines) {
        if (span.type == InlineStyleType::InlineMath) {
            mathCount++;
            assert(span.text == L"x + y = z");
        }
    }
    assert(mathCount == 1);

    // 12. Escaped dollar sign inside math
    std::wstring escapedMathText = L"Expression $x = \\$5$ works.";
    MarkdownDocument docEscMath = MarkdownParser::Parse(escapedMathText);
    bool foundEscMath = false;
    for (const auto& span : docEscMath.blocks[0].inlines) {
        if (span.type == InlineStyleType::InlineMath && span.text == L"x = \\$5") {
            foundEscMath = true;
        }
    }
    assert(foundEscMath);

    // 13. Table backslash preservation for LaTeX math
    std::wstring tableMathMd =
        L"| Function | Description |\n"
        L"|---|---|\n"
        L"| $\\alpha + \\beta$ | Symbols |\n";
    MarkdownDocument docTableMath = MarkdownParser::Parse(tableMathMd);
    assert(docTableMath.blocks.size() == 1);
    assert(docTableMath.blocks[0].type == MarkdownBlockType::Table);
    bool foundAlphaInTable = false;
    for (const auto& span : docTableMath.blocks[0].table.rows[1].cells[0].spans) {
        if (span.type == InlineStyleType::InlineMath && span.text.find(L"\\alpha") != std::wstring::npos) {
            foundAlphaInTable = true;
        }
    }
    assert(foundAlphaInTable);

    // 14. CommonMark angle autolinks: <https://...>
    std::wstring angleUrlText = L"Visit <https://github.com/theneet0/NppMarkdownNext> for updates.";
    MarkdownDocument docAngle = MarkdownParser::Parse(angleUrlText);
    bool foundAngleUrl = false;
    for (const auto& span : docAngle.blocks[0].inlines) {
        if (span.type == InlineStyleType::Link && span.extra == L"https://github.com/theneet0/NppMarkdownNext") {
            foundAngleUrl = true;
            assert(span.text == L"https://github.com/theneet0/NppMarkdownNext");
        }
    }
    assert(foundAngleUrl);

    // 15. Empty emphasis delimiters protection
    std::wstring emptyEmphasisText = L"This is **** and ** not bold.";
    MarkdownDocument docEmptyEmp = MarkdownParser::Parse(emptyEmphasisText);
    for (const auto& span : docEmptyEmp.blocks[0].inlines) {
        if (span.type == InlineStyleType::Bold || span.type == InlineStyleType::BoldItalic) {
            assert(!span.text.empty());
        }
    }

    // 16. Indented preprocessor in C++ syntax highlighter
    std::wstring indentedCpp = L"    #include <vector>";
    auto cppTokens = SyntaxHighlighter::Tokenize(indentedCpp, L"cpp");
    bool foundPreproc = false;
    for (const auto& tok : cppTokens) {
        if (tok.type == HighlightTokenType::Preprocessor) {
            foundPreproc = true;
        }
    }
    assert(foundPreproc);

    std::cout << "  -> Parser Edge Cases PASS" << std::endl;
}

#include "../src/KelkBundle.inc"
#include "../src/ReaderThemes.inc"

void TestReaderThemes() {
    std::cout << "[TEST] Reader themes and legacy settings..." << std::endl;
    {
        // Two Notepad++ instances share one settings file: each keeps the other's change.
        wchar_t temp[MAX_PATH] = {}, file[MAX_PATH] = {};
        assert(GetTempPathW(MAX_PATH, temp) && GetTempFileNameW(temp, L"Npc", 0, file));
        PluginConfig seed;
        assert(seed.Save(file));
        PluginConfig first, second;
        first.Load(file);
        second.Load(file);
        first.contentFontSizePx = 19;
        assert(first.Save(file));
        second.zoomLevel = 1.5f;
        assert(second.Save(file));
        PluginConfig merged;
        merged.Load(file);
        assert(merged.contentFontSizePx == 19 && static_cast<int>(merged.zoomLevel * 100 + 0.5f) == 150);
        DeleteFileW(file);
    }
    PluginConfig config;
    for (int i = 0; i <= static_cast<int>(ReaderTheme::Bearded); ++i) {
        config.theme = static_cast<ReaderTheme>(i);
        std::wstring id = config.ThemeId();
        PluginConfig restored;
        assert(restored.SetThemeId(id));
        assert(restored.theme == config.theme);
    }
    assert(config.SetThemeId(L"bearded-v-gold-d-raynh"));
    assert(config.theme == ReaderTheme::Bearded);
    assert(config.beardedVariant == L"gold-d-raynh");
    assert(!config.SetThemeId(L"bearded-v-\"><script>"));
    assert(!config.SetThemeId(L"unknown"));
    assert(!config.SetThemeId(L"bearded-v-does-not-exist"));
    assert(config.ThemeId() == L"bearded-v-gold-d-raynh");
    assert(std::size(kThemeCatalog) == 77);
    assert(FindTheme(static_cast<ReaderTheme>(999)) == nullptr);
    for (const auto& entry : kThemeCatalog) {
        PluginConfig choice;
        assert(choice.SetThemeId(std::wstring(entry.id)));
        assert(choice.ThemeId() == entry.id);
        assert(choice.theme == entry.theme);
    }
    PluginConfig alias;
    assert(alias.SetThemeId(L"bearded-v-bearded-themanopia"));
    assert(alias.ThemeId() == L"bearded-v-themanopia");
    assert(FindTheme(L"bearded-v-melle-julie-light") && !FindTheme(L"bearded-v-melle-julie-light")->isDark);
    config.showOutline = true;
    config.darkModeOverride = 0;

    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring iniPath(exePath);
    iniPath += L".themes-test.ini";
    assert(config.Save(iniPath));
    PluginConfig loaded;
    loaded.Load(iniPath);
    assert(loaded.ThemeId() == L"bearded-v-gold-d-raynh");
    assert(loaded.showOutline);
    assert(loaded.darkModeOverride == 0);
    assert(loaded.contentFontSizePx == 15);
    assert(loaded.contentLineHeightPercent == 170);
    assert(loaded.contentMaxWidthPx == 860);
    assert(!loaded.wideTables); // tables wider than the text column fit it and scroll sideways by default
    config.contentFontSizePx = 19;
    config.contentLineHeightPercent = 190;
    config.contentMaxWidthPx = 680;
    config.wideTables = true;
    assert(config.Save(iniPath));
    loaded.Load(iniPath);
    assert(loaded.contentFontSizePx == 19 && loaded.contentLineHeightPercent == 190 && loaded.contentMaxWidthPx == 680);
    assert(loaded.wideTables);
    assert(WritePrivateProfileStringW(L"Settings", L"WideTables", nullptr, iniPath.c_str()));
    loaded.Load(iniPath);
    assert(!loaded.wideTables); // a missing key is the default
    assert(WritePrivateProfileStringW(L"Settings", L"ContentFontSizePx", L"999", iniPath.c_str()));
    assert(WritePrivateProfileStringW(L"Settings", L"ContentLineHeightPercent", L"0", iniPath.c_str()));
    assert(WritePrivateProfileStringW(L"Settings", L"ContentMaxWidthPx", L"NaN", iniPath.c_str()));
    loaded.Load(iniPath);
    assert(loaded.contentFontSizePx == 15 && loaded.contentLineHeightPercent == 170 && loaded.contentMaxWidthPx == 860);
    assert(loaded.readerLanguage == L"auto");
    config.readerLanguage = L"ru";
    assert(config.Save(iniPath));
    loaded.Load(iniPath);
    assert(loaded.readerLanguage == L"ru");
    assert(WritePrivateProfileStringW(L"Settings", L"ReaderLanguage", L"de", iniPath.c_str()));
    loaded.Load(iniPath);
    assert(loaded.readerLanguage == L"auto"); // an unknown language falls back to following Notepad++
    assert(DeleteFileW(iniPath.c_str()));
    SetLastError(ERROR_SUCCESS);
    assert(!config.Save(L""));
    assert(GetLastError() == ERROR_INVALID_PARAMETER);

    auto doc = MarkdownParser::Parse(L"# Theme check\n");
    std::string html = HtmlExporter::GeneratePreviewHtml(doc, L"Title", config.theme, 1.0f, false, 0, config.beardedVariant);
    assert(html.find("body.bearded-v-gold-d-raynh") != std::string::npos);
    assert(html.find("<body class=\" bearded-v-gold-d-raynh\">") != std::string::npos);
    assert(html.find("--ink: var(--text-primary)") != std::string::npos);
    auto imageHeading = MarkdownParser::Parse(L"# ![Logo](logo.png)\n");
    auto imageHtml = HtmlExporter::GeneratePreviewComponents(imageHeading, L"Image heading", ReaderTheme::Light);
    assert(imageHtml.bodyHtml.find("id=\"logo\"") != std::string::npos);
    assert(imageHtml.bodyHtml.find("alt=\"Logo\"") != std::string::npos);
    auto aliasHeadings = MarkdownParser::Parse(L"# Intro\n\n# Reader Heading 0\n");
    auto aliasHtml = HtmlExporter::GeneratePreviewComponents(aliasHeadings, L"Canonical headings", ReaderTheme::Light);
    assert(aliasHtml.bodyHtml.find("id=\"intro\"") != std::string::npos);
    assert(aliasHtml.bodyHtml.find("id=\"reader-heading-0\"") != std::string::npos);
    std::cout << "  -> Reader Themes PASS" << std::endl;
}

void TestWebViewBundleIntegrity() {
    std::cout << "[TEST] WebView2 Bundle Integrity & Reader Shell..." << std::endl;

    std::string shell = ReaderShellHtml();
    assert(!shell.empty());

    // 1. Strict size check: must be < 700 KB (well below WebView2 NavigateToString 2MB limit)
    assert(shell.size() < 700000);
    assert(shell.size() > 50000);
    assert(BiDiEngine::Utf8ToWide(shell).size() * sizeof(wchar_t) < 2 * 1024 * 1024);
    assert(shell.find("id=\"theme-fab\"") != std::string::npos);
    assert(shell.find("function openSettingsPopover()") != std::string::npos);
    assert(shell.find("Sync with caret") != std::string::npos);
    assert(shell.find("Auto-show for Markdown") != std::string::npos);
    assert(shell.find("reader-theme-select") == std::string::npos);
    assert(shell.find(s_kelkScripts) != std::string::npos);

    // 2. Pure 100% offline security: zero unescaped http:// URLs
    assert(shell.find("http://") == std::string::npos);
    assert(shell.find("https://cdn.") == std::string::npos);
    assert(shell.find("https://fonts.") == std::string::npos);

    // 3. Kelk BidiView engine CSS classes and root element
    assert(shell.find("bd-root") != std::string::npos);
    assert(shell.find(".bd-doc-rtl") != std::string::npos);
    assert(shell.find(".bd-iso-rtl") != std::string::npos);
    assert(shell.find(".bd-ltr") != std::string::npos);

    // 4. Task checkboxes & interactive click handler
    assert(shell.find("task-checkbox") != std::string::npos);
    assert(shell.find("toggleCheckbox:") != std::string::npos);
    assert(shell.find("customRenderer.checkbox") != std::string::npos);

    // 5. Line tracking & jumpToSource
    assert(shell.find("jumpToSource") != std::string::npos);
    assert(shell.find("jumpToLine:") != std::string::npos);
    assert(shell.find("scrollToLine") != std::string::npos);
    assert(shell.find("customRenderer.table") != std::string::npos);
    assert(shell.find("customRenderer.hr") != std::string::npos);

    // 6. JavaScript error interception & host reporting
    assert(shell.find("window.onerror") != std::string::npos);
    assert(shell.find("unhandledrejection") != std::string::npos);
    assert(shell.find("jsError:") != std::string::npos);

    // 7. Marked & Highlight.js presence
    assert(shell.find("marked") != std::string::npos);
    assert(shell.find("hljs") != std::string::npos);
    assert(shell.find("BidiCore") != std::string::npos);
    assert(shell.find("BidiView") != std::string::npos);

    std::cout << "  -> WebView2 Bundle Integrity PASS" << std::endl;
}

int main() {
    std::cout << "=== Running NppMarkdownPanel Native C++ Unit Tests ===" << std::endl;
    TestNotificationAbi();
    TestBiDiEngine();
    TestMarkdownParser();
    TestSyntaxHighlighter();
    TestHtmlExporter();
    TestPersianDocument();
    TestAdvancedDocument();
    TestParserEdgeCases();
    TestWebViewBundleIntegrity();
    TestReaderThemes();
    TestHeadingIds();
    std::cout << "\n>>> ALL 11 TEST SUITES PASSED SUCCESSFULLY! <<<" << std::endl;
    return 0;
}
