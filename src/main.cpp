// =============================================================================
//  Separatrrr - separador de arquivos (Dear ImGui, Win32 + DirectX 11)
//
//  Reimplementação da interface original (Win32 nativa) do separador de
//  arquivos. Mantém a mesma lógica de filtros, avisos, presets CSV e exportação,
//  e corrige/implementa o que faltava:
//    - Coluna "Copy": escolher individualmente quais arquivos exportar
//      (Selecionar/Desmarcar todos).
//    - Exportação em segundo plano, com barra de progresso e cancelamento,
//      e relatório de erros por arquivo.
//    - Filtros independentes de idioma (antes o tipo de regra era salvo
//      traduzido, e trocar o idioma quebrava os filtros).
//    - CSV em UTF-8 com BOM (acentos PT-BR/FR-FR não são mais corrompidos).
//    - Presets, avisos e configurações salvos ao lado do .exe (portátil).
//    - Busca sem travar a janela, com cancelamento e sem seguir links de pasta.
//    - Janela de avisos com botão Fechar e exportação para CSV.
//    - Traduções para todas as mensagens (antes algumas ficavam em inglês).
// =============================================================================

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winreg.h>
#include <d3d11.h>
#include <dxgi.h>
#include <shobjidl.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <wchar.h>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "i18n.h"

// Recurso do ícone do aplicativo (src/resources.rc).
#ifndef IDI_APP_ICON
#define IDI_APP_ICON 1
#endif

// O backend exige esta declaração explícita (o header a deixa comentada).
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

// =============================================================================
//  Utilitários de texto e caminho
// =============================================================================

std::wstring ToW(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string ToU8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring Trim(const std::wstring& s) {
    const wchar_t* ws = L" \t\r\n";
    size_t a = s.find_first_not_of(ws);
    if (a == std::wstring::npos) return std::wstring();
    size_t b = s.find_last_not_of(ws);
    return s.substr(a, b - a + 1);
}

std::wstring ToLower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

// Busca de subtexto sem diferenciar maiúsculas/minúsculas.
bool ContainsCI(const std::wstring& hay, const std::wstring& needle) {
    if (needle.empty()) return true;
    auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
                          [](wchar_t a, wchar_t b) { return towlower(a) == towlower(b); });
    return it != hay.end();
}

std::string Fmt(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    return buf;
}

// Copia uma string UTF-8 para um buffer de tamanho fixo (sempre terminado em NUL).
void CopyToBuf(char* dst, size_t cap, const std::string& src) {
    if (cap == 0) return;
    std::strncpy(dst, src.c_str(), cap - 1);
    dst[cap - 1] = '\0';
}

std::wstring JoinPath(const std::wstring& dir, const std::wstring& name) {
    if (dir.empty()) return name;
    wchar_t last = dir.back();
    if (last == L'\\' || last == L'/') return dir + name;
    return dir + L"\\" + name;
}

std::wstring EnsureSlash(const std::wstring& dir) {
    if (dir.empty()) return dir;
    wchar_t last = dir.back();
    if (last == L'\\' || last == L'/') return dir;
    return dir + L"\\";
}

std::wstring ExeDir() {
    wchar_t buf[MAX_PATH];
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p = buf;
    size_t pos = p.find_last_of(L'\\');
    return (pos == std::wstring::npos) ? L"." : p.substr(0, pos);
}

bool IsDirectoryPath(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool FileExistsPath(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring SysErrorText(DWORD code) {
    wchar_t* buf = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                 FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, code, 0, (LPWSTR)&buf, 0, nullptr);
    std::wstring s = (n && buf) ? std::wstring(buf) : std::wstring(L"Unknown error");
    if (buf) LocalFree(buf);
    return Trim(s);
}

std::string FormatSize(unsigned long long bytes) {
    if (bytes < 1024ULL) return Fmt("%llu bytes", bytes);
    if (bytes < 1024ULL * 1024) return Fmt("%.2f KB", bytes / 1024.0);
    if (bytes < 1024ULL * 1024 * 1024) return Fmt("%.2f MB", bytes / (1024.0 * 1024.0));
    return Fmt("%.2f GB", bytes / (1024.0 * 1024.0 * 1024.0));
}

// =============================================================================
//  Arquivos de texto (leitura/escrita tolerante a UTF-8 e ANSI)
// =============================================================================

bool ReadAllBytes(const std::wstring& path, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz)) { CloseHandle(h); return false; }
    out.resize((size_t)sz.QuadPart);
    size_t total = 0;
    while (total < out.size()) {
        DWORD want = (DWORD)std::min<size_t>(out.size() - total, 1u << 20);
        DWORD got = 0;
        if (!ReadFile(h, &out[total], want, &got, nullptr) || got == 0) break;
        total += got;
    }
    out.resize(total);
    CloseHandle(h);
    return true;
}

// Decodifica: remove BOM UTF-8; se não for UTF-8 válido, usa a página ANSI do Windows.
std::wstring DecodeText(std::string bytes) {
    if (bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF &&
        (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF) {
        bytes.erase(0, 3);
    }
    if (bytes.empty()) return std::wstring();
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), (int)bytes.size(), nullptr, 0) > 0) {
        return ToW(bytes);
    }
    int n = MultiByteToWideChar(CP_ACP, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_ACP, 0, bytes.data(), (int)bytes.size(), &w[0], n);
    return w;
}

bool ReadTextFile(const std::wstring& path, std::wstring& out) {
    std::string bytes;
    if (!ReadAllBytes(path, bytes)) return false;
    out = DecodeText(bytes);
    return true;
}

bool WriteTextFileUtf8Bom(const std::wstring& path, const std::wstring& text) {
    std::string data = std::string("\xEF\xBB\xBF") + ToU8(text);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(h, data.data(), (DWORD)data.size(), &written, nullptr) && written == data.size();
    CloseHandle(h);
    return ok;
}

std::vector<std::wstring> SplitLines(const std::wstring& text) {
    std::vector<std::wstring> lines;
    size_t start = 0;
    while (start <= text.size()) {
        size_t nl = text.find(L'\n', start);
        std::wstring line = (nl == std::wstring::npos) ? text.substr(start) : text.substr(start, nl - start);
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        lines.push_back(line);
        if (nl == std::wstring::npos) break;
        start = nl + 1;
    }
    return lines;
}

// Parser CSV com aspas ("" dentro de campo entre aspas = aspas literal).
std::vector<std::wstring> ParseCsvLine(const std::wstring& line) {
    std::vector<std::wstring> out;
    std::wstring cur;
    bool inQuotes = false;
    for (size_t i = 0; i < line.size(); ++i) {
        wchar_t c = line[i];
        if (inQuotes) {
            if (c == L'"') {
                if (i + 1 < line.size() && line[i + 1] == L'"') { cur += L'"'; ++i; }
                else inQuotes = false;
            } else {
                cur += c;
            }
        } else {
            if (c == L'"') inQuotes = true;
            else if (c == L',') { out.push_back(Trim(cur)); cur.clear(); }
            else cur += c;
        }
    }
    out.push_back(Trim(cur));
    return out;
}

std::wstring CsvQuote(const std::wstring& s) {
    std::wstring r = L"\"";
    for (wchar_t c : s) {
        if (c == L'"') r += L"\"\"";
        else r += c;
    }
    r += L"\"";
    return r;
}

// Lê uma coluna de um CSV (cabeçalho = headerName) e devolve valores em minúsculas.
std::vector<std::wstring> GetCsvColumnValues(const std::wstring& path, const std::wstring& headerName) {
    std::vector<std::wstring> values;
    if (headerName.empty()) return values;
    std::wstring text;
    if (!ReadTextFile(path, text)) return values;
    std::vector<std::wstring> lines = SplitLines(text);
    if (lines.empty()) return values;

    std::vector<std::wstring> headers = ParseCsvLine(lines[0]);
    ptrdiff_t col = -1;
    for (ptrdiff_t i = 0; i < (ptrdiff_t)headers.size(); ++i) {
        if (headers[i] == headerName) { col = i; break; }
    }
    if (col < 0) return values;

    for (size_t r = 1; r < lines.size(); ++r) {
        if (Trim(lines[r]).empty()) continue;
        std::vector<std::wstring> tokens = ParseCsvLine(lines[r]);
        if (col < (ptrdiff_t)tokens.size()) {
            std::wstring v = ToLower(tokens[col]);
            if (!v.empty()) values.push_back(v);
        }
    }
    return values;
}

// =============================================================================
//  Tradução
// =============================================================================

const char* kLangs[] = { "EN-US", "PT-BR", "FR-FR" };

std::string g_Lang = "EN-US";
int g_LangIdx = 0;
bool g_LangUserSet = false;   // true se o usuário escolheu o idioma (salvo nas configurações)
bool g_ThemeUserSet = false;  // true se o usuário escolheu o tema
std::map<std::string, std::map<std::string, std::string>> g_Tr;

void InitTranslations() {
    for (const auto& e : kI18n) g_Tr[e.lang][e.key] = e.text;
}

const char* Tr(const char* key) {
    auto l = g_Tr.find(g_Lang);
    if (l != g_Tr.end()) {
        auto it = l->second.find(key);
        if (it != l->second.end()) return it->second.c_str();
    }
    return key;
}

// Idioma do sistema: português -> PT-BR, francês -> FR-FR, qualquer outro -> EN-US.
void DetectSystemLanguage() {
    wchar_t name[85] = L"";
    std::string chosen = "EN-US";
    if (GetUserDefaultLocaleName(name, 85) > 0) {
        std::wstring l = ToLower(name);
        if (l.rfind(L"pt", 0) == 0) chosen = "PT-BR";
        else if (l.rfind(L"fr", 0) == 0) chosen = "FR-FR";
    }
    for (int i = 0; i < 3; ++i) {
        if (chosen == kLangs[i]) { g_LangIdx = i; g_Lang = kLangs[i]; }
    }
}

// Tema do sistema: "Modo do aplicativo" = Escuro (AppsUseLightTheme = 0).
bool SystemPrefersDarkTheme() {
    DWORD value = 1, size = sizeof(value);
    LSTATUS st = RegGetValueW(HKEY_CURRENT_USER,
                              L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                              L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
    if (st != ERROR_SUCCESS) return false;  // sem informação: usa tema claro
    return value == 0;
}

// Verdadeiro se "text" é a tradução de "key" em QUALQUER idioma (para ler CSVs antigos).
bool MatchesAnyLang(const char* key, const std::wstring& text) {
    for (const char* lang : kLangs) {
        auto l = g_Tr.find(lang);
        if (l == g_Tr.end()) continue;
        auto it = l->second.find(key);
        if (it != l->second.end() && ToLower(ToW(it->second)) == ToLower(text)) return true;
    }
    return false;
}

// =============================================================================
//  Modelo de dados
// =============================================================================

enum class Ctx { FileName, FolderPath, FileType };
enum class Mode { Inclusive, Exclusive, NotContains, Required };

const char* CtxCsv(Ctx c) {
    switch (c) {
        case Ctx::FileName: return "FileName";
        case Ctx::FolderPath: return "Folderpath";
        default: return "FileType";
    }
}

const char* CtxUiKey(Ctx c) {
    switch (c) {
        case Ctx::FileName: return "File Name";
        case Ctx::FolderPath: return "Folder Path";
        default: return "File Type";
    }
}

const char* ModeKey(Mode m) {
    switch (m) {
        case Mode::Inclusive: return "Contains (Inclusive)";
        case Mode::Exclusive: return "Contains (Exclusive)";
        case Mode::NotContains: return "Doesn't Contain";
        default: return "Required";
    }
}

// Sempre grava em inglês (independente do idioma da interface).
const char* ModeCsv(Mode m) {
    switch (m) {
        case Mode::Inclusive: return "Contains (Inclusive)";
        case Mode::Exclusive: return "Contains (Exclusive)";
        case Mode::NotContains: return "Doesn't Contain";
        default: return "Required";
    }
}

bool ParseCtx(const std::wstring& s, Ctx& out) {
    std::wstring t = ToLower(Trim(s));
    if (t == L"filename") { out = Ctx::FileName; return true; }
    if (t == L"folderpath") { out = Ctx::FolderPath; return true; }
    if (t == L"filetype") { out = Ctx::FileType; return true; }
    return false;
}

// Aceita o texto em inglês ou em qualquer idioma da interface.
bool ParseMode(const std::wstring& s, Mode& out) {
    std::wstring t = Trim(s);
    const Mode all[] = { Mode::Inclusive, Mode::Exclusive, Mode::NotContains, Mode::Required };
    for (Mode m : all) {
        if (ToLower(ToW(ModeCsv(m))) == ToLower(t) || MatchesAnyLang(ModeKey(m), t)) {
            out = m;
            return true;
        }
    }
    return false;
}

struct FileEntry {
    std::wstring name;     // nome com extensão
    std::wstring folder;   // pasta terminando em '\'
    std::wstring ext;      // extensão sem o ponto
    unsigned long long size = 0;
    bool copy = true;      // marcado para exportar (coluna "Copy")

    std::wstring FullPath() const { return JoinPath(folder, name); }
};

struct FilterRow {
    bool enabled = true;
    Ctx ctx = Ctx::FileName;
    Mode mode = Mode::Inclusive;
    std::wstring value;
    bool selected = false;  // seleção na interface (não é salva)
};

struct WarningGroup {
    bool missing = false;            // false = duplicado, true = obrigatório ausente
    std::wstring name;
    std::vector<std::wstring> folders;  // só para duplicados
};

struct ActiveFilters {
    bool csvEnabled = false;
    std::vector<std::wstring> csvValues;
    std::vector<std::wstring> requiredTypes;
    std::vector<FilterRow> rules;  // somente FileName / FolderPath
};

// =============================================================================
//  Estado global
// =============================================================================

HWND g_hWnd = nullptr;
float g_Scale = 1.0f;

// Dados
std::vector<FileEntry> g_AllFiles;
std::vector<size_t> g_Visible;
std::vector<WarningGroup> g_Warnings;          // visíveis
std::vector<WarningGroup> g_FilteredWarnings;  // ocultos pelos filtros
std::vector<FilterRow> g_Filters;
std::vector<std::string> g_Presets;            // "" = nenhum
std::string g_PresetName;
bool g_FiltersDirty = true;
int g_SortCol = 0;        // 0 = sem ordenação, 1 = nome, 2 = pasta, 3 = tipo
bool g_SortAsc = true;

// Entradas da interface (UTF-8)
char g_bufSearch[1024] = "";
char g_bufTarget[1024] = "";
char g_bufFileList[1024] = "";
char g_bufFName[512] = "step, dxf, pdf";
char g_bufFPath[512] = "C:\\Windows";
char g_bufFType[512] = "step, dxf, pdf";
int g_fnModeIdx = 0;   // 0 Inclusivo, 1 Exclusivo, 2 Não contém
int g_fpModeIdx = 0;
bool g_DarkTheme = false;
bool g_ShowFiltered = false;

// Cabeçalho do CSV de lista de arquivos
std::vector<std::wstring> g_Headers;
int g_HeaderIdx = 0;
bool g_HeaderEnabled = false;
std::string g_LoadedFileListPath;
bool g_FileListLoadedOnce = false;

// Mensagens transitórias
const char* g_MsgKey = nullptr;

// Busca (thread)
std::atomic<bool> g_SearchRunning{false};
std::atomic<bool> g_SearchCancel{false};
std::atomic<bool> g_SearchDone{false};
std::atomic<unsigned long long> g_SearchFound{0};
std::vector<FileEntry> g_SearchBuffer;   // escrito só pela thread até g_SearchDone
std::wstring g_SearchRoot;
HANDLE g_SearchThread = nullptr;

// Cópia (thread)
std::atomic<bool> g_CopyRunning{false};
std::atomic<bool> g_CopyDone{false};
volatile BOOL g_CopyCancelFlag = FALSE;
std::atomic<unsigned long long> g_CopyDoneBytes{0};
std::atomic<unsigned long long> g_CopyFileBase{0};
std::atomic<int> g_CopyIndex{0};
struct CopyItem { std::wstring src; std::wstring name; unsigned long long size; };
std::vector<CopyItem> g_CopyItems;
std::wstring g_CopyTarget;
unsigned long long g_CopyTotalBytes = 0;
std::vector<std::wstring> g_CopyErrors;   // escrito só pela thread
int g_CopyOk = 0;
bool g_CopyCancelled = false;
HANDLE g_CopyThread = nullptr;

// Ações adiadas (diálogos nativos rodam fora do quadro do ImGui)
enum class Pending { None, SearchFolder, TargetFolder, FileList, ImportFilter, ExportFilter, ExportWarnings };
Pending g_Pending = Pending::None;

// Popups
struct MsgPopup { std::string title; std::string body; std::vector<std::string> list; };
MsgPopup g_Msg;
bool g_OpenMsg = false;
std::string g_ConfirmText;
bool g_OpenConfirm = false;
bool g_OpenWarn = false;

// =============================================================================
//  Abertura de diálogos nativos (IFileDialog)
// =============================================================================

std::wstring PickPath(bool save, bool folder, const wchar_t* desc, const wchar_t* spec) {
    std::wstring result;
    IFileDialog* pfd = nullptr;
    HRESULT hr = CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr,
                                  CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pfd));
    if (FAILED(hr) || !pfd) return result;

    if (folder) {
        DWORD opts = 0;
        if (SUCCEEDED(pfd->GetOptions(&opts))) pfd->SetOptions(opts | FOS_PICKFOLDERS);
    } else {
        COMDLG_FILTERSPEC specs[] = { { desc, spec }, { L"All Files", L"*.*" } };
        pfd->SetFileTypes(2, specs);
        pfd->SetFileTypeIndex(1);
        pfd->SetDefaultExtension(L"csv");
    }

    if (SUCCEEDED(pfd->Show(g_hWnd))) {
        IShellItem* psi = nullptr;
        if (SUCCEEDED(pfd->GetResult(&psi)) && psi) {
            PWSTR p = nullptr;
            if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) {
                result = p;
                CoTaskMemFree(p);
            }
            psi->Release();
        }
    }
    pfd->Release();
    return result;
}

// =============================================================================
//  Filtros
// =============================================================================

// Converte "a, b, c" em valores individuais (sem vazios).
std::vector<std::wstring> SplitValues(const std::wstring& text) {
    std::vector<std::wstring> out;
    size_t start = 0;
    while (start <= text.size()) {
        size_t comma = text.find(L',', start);
        std::wstring part = (comma == std::wstring::npos) ? text.substr(start) : text.substr(start, comma - start);
        part = Trim(part);
        if (!part.empty()) out.push_back(part);
        if (comma == std::wstring::npos) break;
        start = comma + 1;
    }
    return out;
}

void AddFilters(const char* buf, Ctx ctx, Mode mode) {
    std::vector<std::wstring> values = SplitValues(ToW(buf));
    for (const auto& v : values) {
        FilterRow row;
        row.enabled = true;
        row.ctx = ctx;
        row.mode = mode;
        row.value = v;
        g_Filters.push_back(row);
    }
    if (!values.empty()) g_FiltersDirty = true;
}

// Lê um CSV de filtros. Aceita o formato antigo (com tipos traduzidos).
bool ImportFiltersFromFile(const std::wstring& path, std::vector<FilterRow>& out) {
    std::wstring text;
    if (!ReadTextFile(path, text)) return false;
    std::vector<std::wstring> lines = SplitLines(text);
    out.clear();
    for (size_t i = 1; i < lines.size(); ++i) {  // pula cabeçalho
        if (Trim(lines[i]).empty()) continue;
        std::vector<std::wstring> t = ParseCsvLine(lines[i]);
        if (t.size() < 4) continue;
        FilterRow row;
        row.enabled = (ToLower(t[0]) == L"true");
        if (!ParseCtx(t[1], row.ctx)) continue;
        if (!ParseMode(t[2], row.mode)) continue;
        row.value = t[3];
        if (row.value.empty()) continue;
        out.push_back(row);
    }
    return true;
}

bool ExportFiltersToFile(const std::wstring& path) {
    std::wstring out = L"Enabled,Context,Type,String\n";
    for (const auto& f : g_Filters) {
        out += f.enabled ? L"TRUE," : L"FALSE,";
        out += CsvQuote(ToW(CtxCsv(f.ctx))) + L",";
        out += CsvQuote(ToW(ModeCsv(f.mode))) + L",";
        out += CsvQuote(f.value) + L"\n";
    }
    return WriteTextFileUtf8Bom(path, out);
}

// Lista de presets: arquivos filter*.csv ao lado do .exe.
void ScanPresets() {
    g_Presets.clear();
    g_Presets.push_back(std::string());
    std::vector<std::string> found;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(JoinPath(ExeDir(), L"filter*.csv").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring f = fd.cFileName;
            std::wstring lf = ToLower(f);
            if (f.size() > 10 && lf.compare(0, 6, L"filter") == 0 && lf.compare(lf.size() - 4, 4, L".csv") == 0) {
                found.push_back(ToU8(f.substr(6, f.size() - 10)));
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::sort(found.begin(), found.end());
    for (auto& n : found) g_Presets.push_back(n);
}

// Lê os cabeçalhos do CSV de lista (primeira linha).
void LoadHeadersFromFileList() {
    g_Headers.clear();
    g_HeaderIdx = 0;
    std::wstring path = Trim(ToW(g_bufFileList));
    if (path.empty() || !FileExistsPath(path)) {
        g_HeaderEnabled = false;
        return;
    }
    std::wstring text;
    if (ReadTextFile(path, text)) {
        std::vector<std::wstring> lines = SplitLines(text);
        if (!lines.empty()) {
            for (const auto& h : ParseCsvLine(lines[0])) {
                if (!h.empty()) g_Headers.push_back(h);
            }
        }
    }
    g_HeaderEnabled = !g_Headers.empty();
}

// Recarrega cabeçalhos quando o caminho da lista muda (digitado ou escolhido).
void SyncFileListHeaders() {
    std::string cur = g_bufFileList;
    if (!g_FileListLoadedOnce || cur != g_LoadedFileListPath) {
        g_FileListLoadedOnce = true;
        g_LoadedFileListPath = cur;
        LoadHeadersFromFileList();
        g_FiltersDirty = true;
    }
}

// Regra principal de filtragem (mesma semântica do programa original).
bool IsFileAllowed(const FileEntry& e, const ActiveFilters& af) {
    // 1. Lista CSV: o nome precisa conter algum valor da coluna escolhida.
    if (af.csvEnabled && !af.csvValues.empty()) {
        std::wstring lowerName = ToLower(e.name);
        bool match = false;
        for (const auto& v : af.csvValues) {
            if (lowerName.find(v) != std::wstring::npos) { match = true; break; }
        }
        if (!match) return false;
    }

    // 2. Tipos obrigatórios
    if (!af.requiredTypes.empty()) {
        std::wstring ext = ToLower(e.ext);
        bool ok = false;
        for (const auto& t : af.requiredTypes) {
            if (ext == t) { ok = true; break; }
        }
        if (!ok) return false;
    }

    // 3. "Não contém" (sempre exclui)
    for (const auto& r : af.rules) {
        if (r.mode != Mode::NotContains) continue;
        const std::wstring& target = (r.ctx == Ctx::FileName) ? e.name : e.folder;
        if (ContainsCI(target, r.value)) return false;
    }

    // 4. "Contém (Exclusivo)": todas as regras exclusivas precisam bater (E).
    bool hasExName = false, exNameOk = true;
    bool hasExFolder = false, exFolderOk = true;
    for (const auto& r : af.rules) {
        if (r.mode != Mode::Exclusive) continue;
        if (r.ctx == Ctx::FileName) {
            hasExName = true;
            if (!ContainsCI(e.name, r.value)) exNameOk = false;
        } else {
            hasExFolder = true;
            if (!e.folder.empty() && !ContainsCI(e.folder, r.value)) exFolderOk = false;
        }
    }
    if (hasExName && !exNameOk) return false;
    if (hasExFolder && !exFolderOk) return false;

    // 5. "Contém (Inclusivo)": basta bater uma (OU), se não houver exclusivo do mesmo tipo.
    if (!hasExName) {
        bool any = false, ok = false;
        for (const auto& r : af.rules) {
            if (r.mode != Mode::Inclusive || r.ctx != Ctx::FileName) continue;
            any = true;
            if (ContainsCI(e.name, r.value)) { ok = true; break; }
        }
        if (any && !ok) return false;
    }
    if (!hasExFolder) {
        bool any = false, ok = false;
        for (const auto& r : af.rules) {
            if (r.mode != Mode::Inclusive || r.ctx != Ctx::FolderPath) continue;
            any = true;
            if (e.folder.empty() || ContainsCI(e.folder, r.value)) { ok = true; break; }
        }
        if (any && !ok) return false;
    }
    return true;
}

// Ordena g_Visible conforme a coluna escolhida na tabela.
void SortVisible() {
    if (g_SortCol == 0) return;
    const bool asc = g_SortAsc;
    const int col = g_SortCol;
    std::stable_sort(g_Visible.begin(), g_Visible.end(), [&](size_t a, size_t b) {
        const FileEntry& x = g_AllFiles[a];
        const FileEntry& y = g_AllFiles[b];
        int r = 0;
        if (col == 1) r = _wcsicmp(x.name.c_str(), y.name.c_str());
        else if (col == 2) r = _wcsicmp(x.folder.c_str(), y.folder.c_str());
        else if (col == 3) r = _wcsicmp(x.ext.c_str(), y.ext.c_str());
        if (r == 0) return a < b;
        return asc ? (r < 0) : (r > 0);
    });
}

// Recalcula a lista visível e os avisos.
void RebuildView() {
    g_FiltersDirty = false;
    g_Visible.clear();
    g_Warnings.clear();
    g_FilteredWarnings.clear();
    if (g_AllFiles.empty()) return;

    ActiveFilters af;
    af.csvEnabled = g_HeaderEnabled && !g_Headers.empty() && g_HeaderIdx >= 0 &&
                    g_HeaderIdx < (int)g_Headers.size();
    if (af.csvEnabled) {
        af.csvValues = GetCsvColumnValues(Trim(ToW(g_bufFileList)), g_Headers[g_HeaderIdx]);
    }
    for (const auto& f : g_Filters) {
        if (!f.enabled) continue;
        if (f.ctx == Ctx::FileType) {
            if (f.mode != Mode::Required) continue;
            for (auto t : SplitValues(f.value)) {
                while (!t.empty() && t[0] == L'.') t.erase(0, 1);
                t = ToLower(Trim(t));
                if (!t.empty()) af.requiredTypes.push_back(t);
            }
        } else {
            af.rules.push_back(f);
        }
    }

    std::vector<char> visible(g_AllFiles.size(), 0);
    for (size_t i = 0; i < g_AllFiles.size(); ++i) {
        if (IsFileAllowed(g_AllFiles[i], af)) {
            visible[i] = 1;
            g_Visible.push_back(i);
        }
    }
    SortVisible();

    // Avisos de duplicados (pelo nome, em qualquer pasta)
    std::map<std::wstring, std::vector<size_t>> byName;
    for (size_t i = 0; i < g_AllFiles.size(); ++i) byName[ToLower(g_AllFiles[i].name)].push_back(i);
    for (const auto& kv : byName) {
        if (kv.second.size() < 2) continue;
        WarningGroup g;
        g.missing = false;
        g.name = g_AllFiles[kv.second[0]].name;
        bool anyVisible = false;
        for (size_t idx : kv.second) {
            g.folders.push_back(g_AllFiles[idx].folder);
            if (visible[idx]) anyVisible = true;
        }
        (anyVisible ? g_Warnings : g_FilteredWarnings).push_back(g);
    }

    // Avisos de arquivos obrigatórios ausentes (lista CSV x tipos obrigatórios)
    if (!af.csvValues.empty() && !af.requiredTypes.empty()) {
        std::set<std::wstring> found;
        for (const auto& e : g_AllFiles) found.insert(ToLower(e.name));
        for (const auto& name : af.csvValues) {
            for (const auto& ext : af.requiredTypes) {
                std::wstring expected = name + L"." + ext;
                if (found.count(expected)) continue;
                FileEntry dummy;
                dummy.name = expected;
                dummy.ext = ext;
                WarningGroup g;
                g.missing = true;
                g.name = expected;
                (IsFileAllowed(dummy, af) ? g_Warnings : g_FilteredWarnings).push_back(g);
            }
        }
    }

}

// =============================================================================
//  Busca de arquivos (thread de trabalho)
// =============================================================================

void WalkDirectory(const std::wstring& rootDir, std::vector<FileEntry>& out) {
    std::vector<std::wstring> stack;
    stack.push_back(EnsureSlash(rootDir));
    while (!stack.empty()) {
        if (g_SearchCancel) return;
        std::wstring dir = stack.back();
        stack.pop_back();

        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(JoinPath(dir, L"*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (g_SearchCancel) break;
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                // Não segue links simbólicos/junções (evita laços infinitos).
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                    stack.push_back(JoinPath(dir, fd.cFileName) + L"\\");
                }
            } else {
                FileEntry e;
                e.name = fd.cFileName;
                e.folder = dir;
                size_t dot = e.name.rfind(L'.');
                e.ext = (dot == std::wstring::npos) ? std::wstring() : e.name.substr(dot + 1);
                e.size = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
                out.push_back(std::move(e));
                g_SearchFound.fetch_add(1);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}

DWORD WINAPI SearchThreadProc(LPVOID) {
    g_SearchBuffer.clear();
    WalkDirectory(g_SearchRoot, g_SearchBuffer);
    g_SearchDone = true;
    return 0;
}

void StartSearch() {
    std::wstring root = Trim(ToW(g_bufSearch));
    if (root.empty()) {
        g_Msg = { Tr("Missing Input"), Tr("Select folder to search first."), {} };
        g_OpenMsg = true;
        return;
    }
    if (!IsDirectoryPath(root)) {
        g_Msg = { Tr("Error"), Tr("Search folder invalid."), {} };
        g_OpenMsg = true;
        return;
    }
    g_SearchRoot = EnsureSlash(root);
    g_SearchCancel = false;
    g_SearchDone = false;
    g_SearchFound = 0;
    g_Visible.clear();
    g_Warnings.clear();
    g_FilteredWarnings.clear();
    g_SearchRunning = true;
    g_SearchThread = CreateThread(nullptr, 0, SearchThreadProc, nullptr, 0, nullptr);
    if (!g_SearchThread) {
        g_SearchRunning = false;
        g_Msg = { Tr("Error"), Tr("Error: Could not start search thread."), {} };
        g_OpenMsg = true;
        return;
    }
    g_MsgKey = "Search started. Scanning directory structure...";
}

// Chamado no quadro, quando a thread de busca termina.
void MergeSearchResults() {
    WaitForSingleObject(g_SearchThread, INFINITE);
    CloseHandle(g_SearchThread);
    g_SearchThread = nullptr;
    g_AllFiles.swap(g_SearchBuffer);
    g_SearchBuffer.clear();
    g_SearchRunning = false;
    g_FiltersDirty = true;
    g_MsgKey = g_SearchCancel ? "Search cancelled by user." : nullptr;
}

// =============================================================================
//  Exportação (thread de trabalho, com progresso e cancelamento)
// =============================================================================

std::wstring UniqueTargetPath(const std::wstring& dir, const std::wstring& name) {
    std::wstring full = JoinPath(dir, name);
    if (GetFileAttributesW(full.c_str()) == INVALID_FILE_ATTRIBUTES) return full;

    std::wstring base = name, ext;
    size_t dot = name.rfind(L'.');
    if (dot != std::wstring::npos && dot > 0) {
        base = name.substr(0, dot);
        ext = name.substr(dot);
    }
    for (int n = 1; n < 100000; ++n) {
        full = JoinPath(dir, base + L" (" + std::to_wstring(n) + L")" + ext);
        if (GetFileAttributesW(full.c_str()) == INVALID_FILE_ATTRIBUTES) return full;
    }
    return full;
}

DWORD CALLBACK CopyProgressRoutine(LARGE_INTEGER, LARGE_INTEGER transferred, LARGE_INTEGER, LARGE_INTEGER,
                                   DWORD, DWORD, HANDLE, HANDLE, LPVOID) {
    g_CopyDoneBytes = g_CopyFileBase.load() + (unsigned long long)transferred.QuadPart;
    return g_CopyCancelFlag ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}

DWORD WINAPI CopyThreadProc(LPVOID) {
    unsigned long long processed = 0;
    for (size_t i = 0; i < g_CopyItems.size(); ++i) {
        if (g_CopyCancelFlag) { g_CopyCancelled = true; break; }
        const CopyItem& it = g_CopyItems[i];
        g_CopyIndex = (int)i + 1;
        std::wstring dst = UniqueTargetPath(g_CopyTarget, it.name);
        g_CopyFileBase = processed;
        BOOL ok = CopyFileExW(it.src.c_str(), dst.c_str(), CopyProgressRoutine, nullptr,
                              (LPBOOL)&g_CopyCancelFlag, 0);
        if (ok) {
            g_CopyOk++;
            processed += it.size;
        } else {
            DWORD err = GetLastError();
            DeleteFileW(dst.c_str());  // remove cópia parcial
            if (err == ERROR_REQUEST_ABORTED) { g_CopyCancelled = true; break; }
            g_CopyErrors.push_back(it.name + L": " + SysErrorText(err));
        }
        g_CopyDoneBytes = processed;
    }
    g_CopyDone = true;
    return 0;
}

void BeginCopy() {
    g_CopyCancelFlag = FALSE;
    g_CopyCancelled = false;
    g_CopyErrors.clear();
    g_CopyOk = 0;
    g_CopyDoneBytes = 0;
    g_CopyFileBase = 0;
    g_CopyIndex = 0;
    g_CopyDone = false;
    g_CopyRunning = true;
    g_CopyThread = CreateThread(nullptr, 0, CopyThreadProc, nullptr, 0, nullptr);
    if (!g_CopyThread) {
        g_CopyRunning = false;
        g_Msg = { Tr("Error"), Tr("Export Error"), {} };
        g_OpenMsg = true;
        return;
    }
    g_MsgKey = "Exporting files...";
}

void FinishCopy() {
    WaitForSingleObject(g_CopyThread, INFINITE);
    CloseHandle(g_CopyThread);
    g_CopyThread = nullptr;
    g_CopyRunning = false;

    std::string body;
    if (g_CopyCancelled) body = Tr("Export cancelled by user.");
    else body = Tr("Export complete.");
    body += "\n" + std::string(Tr("Copied:")) + " " + std::to_string(g_CopyOk);
    if (!g_CopyErrors.empty()) body += "\n" + std::string(Tr("Errors:")) + " " + std::to_string(g_CopyErrors.size());

    g_Msg.title = Tr("Result");
    g_Msg.body = body;
    g_Msg.list.clear();
    for (const auto& e : g_CopyErrors) g_Msg.list.push_back(ToU8(e));
    g_OpenMsg = true;
    g_MsgKey = "Export finished.";
}

// Monta a exportação com validações e pede confirmação.
void StartExportRequest() {
    std::wstring target = Trim(ToW(g_bufTarget));
    if (target.empty()) {
        g_Msg = { Tr("Missing Input"), Tr("Please select a target folder."), {} };
        g_OpenMsg = true;
        return;
    }
    if (!IsDirectoryPath(target)) {
        g_Msg = { Tr("Error"), Tr("Target directory invalid."), {} };
        g_OpenMsg = true;
        return;
    }

    g_CopyItems.clear();
    unsigned long long total = 0;
    for (size_t idx : g_Visible) {
        const FileEntry& e = g_AllFiles[idx];
        if (!e.copy) continue;
        g_CopyItems.push_back({ e.FullPath(), e.name, e.size });
        total += e.size;
    }
    if (g_CopyItems.empty()) {
        g_Msg = { Tr("Info"), Tr("No files in the list."), {} };
        g_OpenMsg = true;
        return;
    }

    ULARGE_INTEGER freeAvail, totalBytes, totalFree;
    if (GetDiskFreeSpaceExW(target.c_str(), &freeAvail, &totalBytes, &totalFree) &&
        freeAvail.QuadPart < total) {
        g_Msg = { Tr("Error"),
                  std::string(Tr("Insufficient disk space on target drive.")) + "\n\n" + Tr("Required:") + " " +
                      FormatSize(total) + "\n" + Tr("Available:") + " " + FormatSize(freeAvail.QuadPart),
                  {} };
        g_OpenMsg = true;
        return;
    }

    g_CopyTarget = target;
    g_CopyTotalBytes = total;
    g_ConfirmText = Fmt(Tr("You are about to copy %d files."), (int)g_CopyItems.size()) + "\n" +
                    Tr("Total size:") + " " + FormatSize(total);
    g_OpenConfirm = true;
}

// =============================================================================
//  Avisos: CSV
// =============================================================================

bool SaveWarningsCsv(const std::wstring& path) {
    std::wstring out = L"Warning,Filename,Path\n";
    auto emit = [&](const WarningGroup& g) {
        if (g.missing) {
            out += CsvQuote(ToW(Tr("Missing"))) + L"," + CsvQuote(g.name) + L",\"\"\n";
        } else {
            for (const auto& f : g.folders) {
                out += CsvQuote(ToW(Tr("Duplicate"))) + L"," + CsvQuote(g.name) + L"," + CsvQuote(f) + L"\n";
            }
        }
    };
    for (const auto& g : g_Warnings) emit(g);
    if (g_ShowFiltered) for (const auto& g : g_FilteredWarnings) emit(g);
    return WriteTextFileUtf8Bom(path, out);
}

// =============================================================================
//  Configurações (settings.ini ao lado do .exe)
// =============================================================================

std::wstring SettingsPath() { return JoinPath(ExeDir(), L"Separatrrr.ini"); }

void LoadSettings() {
    std::wstring text;
    if (!ReadTextFile(SettingsPath(), text)) return;
    for (const auto& line : SplitLines(text)) {
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring k = Trim(line.substr(0, eq));
        std::wstring v = Trim(line.substr(eq + 1));
        std::string vu = ToU8(v);
        if (k == L"lang") {
            for (int i = 0; i < 3; ++i) {
                if (v == ToW(kLangs[i])) { g_LangIdx = i; g_Lang = kLangs[i]; g_LangUserSet = true; }
            }
        } else if (k == L"theme") {
            g_DarkTheme = (v == L"dark");
            g_ThemeUserSet = true;
        } else if (k == L"search") {
            CopyToBuf(g_bufSearch, sizeof(g_bufSearch), vu);
        } else if (k == L"target") {
            CopyToBuf(g_bufTarget, sizeof(g_bufTarget), vu);
        } else if (k == L"filelist") {
            CopyToBuf(g_bufFileList, sizeof(g_bufFileList), vu);
        } else if (k == L"showFiltered") {
            g_ShowFiltered = (v == L"1");
        }
    }
}

void SaveSettings() {
    std::wstring text;
    if (g_LangUserSet) text += L"lang=" + ToW(kLangs[g_LangIdx]) + L"\n";
    if (g_ThemeUserSet) text += std::wstring(L"theme=") + (g_DarkTheme ? L"dark" : L"light") + L"\n";
    text += L"search=" + ToW(g_bufSearch) + L"\n";
    text += L"target=" + ToW(g_bufTarget) + L"\n";
    text += L"filelist=" + ToW(g_bufFileList) + L"\n";
    text += std::wstring(L"showFiltered=") + (g_ShowFiltered ? L"1" : L"0") + L"\n";
    WriteTextFileUtf8Bom(SettingsPath(), text);
}

// =============================================================================
//  Interface (ImGui)
// =============================================================================

void ApplyTheme() {
    if (g_DarkTheme) ImGui::StyleColorsDark();
    else ImGui::StyleColorsLight();
}

ImVec4 WarnColor() { return ImVec4(0.78f, 0.20f, 0.20f, 1.0f); }

float ButtonWidthFor(const char* text) {
    return ImGui::CalcTextSize(text).x + ImGui::GetStyle().FramePadding.x * 2.0f;
}

void DrawFolderOps() {
    ImGui::BeginChild("##grp_folder", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    ImGui::SeparatorText(Tr("Folder Operations"));

    const char* labels[3] = { Tr("Search Folder"), Tr("Target Folder"), Tr("File List") };
    char* bufs[3] = { g_bufSearch, g_bufTarget, g_bufFileList };
    Pending pend[3] = { Pending::SearchFolder, Pending::TargetFolder, Pending::FileList };
    float btnW = 0.0f;
    for (const char* l : labels) btnW = std::max(btnW, ButtonWidthFor(l));

    for (int i = 0; i < 3; ++i) {
        ImGui::PushID(i);
        if (ImGui::Button(labels[i], ImVec2(btnW, 0))) g_Pending = pend[i];
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##path", bufs[i], 1024);
        ImGui::PopID();
    }
    ImGui::EndChild();
}

// Bloco de um tipo de filtro (nome, pasta ou tipo de arquivo).
void DrawRuleBlock(const char* id, const char* titleKey, char* buf, size_t cap, int* modeIdx, bool withModes,
                   Ctx ctx, const char* addKey) {
    ImGui::PushID(id);
    ImGui::TextUnformatted(Tr(titleKey));
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputText("##value", buf, cap);
    if (withModes) {
        ImGui::RadioButton(Tr("Contains (Inclusive)"), modeIdx, 0);
        ImGui::RadioButton(Tr("Contains (Exclusive)"), modeIdx, 1);
        ImGui::RadioButton(Tr("Doesn't Contain"), modeIdx, 2);
    }
    if (ImGui::Button(Tr(addKey))) {
        Mode m = Mode::Required;
        if (withModes) m = (*modeIdx == 0) ? Mode::Inclusive : (*modeIdx == 1) ? Mode::Exclusive : Mode::NotContains;
        AddFilters(buf, ctx, m);
    }
    ImGui::PopID();
}

void DrawFilterConfig() {
    ImGui::BeginChild("##grp_filter", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    ImGui::SeparatorText(Tr("Filter Configuration"));

    float avail = ImGui::GetContentRegionAvail().x;
    float leftW = avail * 0.40f - ImGui::GetStyle().ItemSpacing.x;

    // ----- Coluna esquerda: criação de regras -----
    ImGui::BeginChild("##flt_left", ImVec2(leftW, 0), ImGuiChildFlags_AutoResizeY);
    DrawRuleBlock("fname", "File Name", g_bufFName, sizeof(g_bufFName), &g_fnModeIdx, true, Ctx::FileName,
                  "Add File Name Filter");
    ImGui::Separator();
    DrawRuleBlock("fpath", "Folder Path", g_bufFPath, sizeof(g_bufFPath), &g_fpModeIdx, true, Ctx::FolderPath,
                  "Add Folder Path Filter");
    ImGui::Separator();
    DrawRuleBlock("ftype", "File Type (Required)", g_bufFType, sizeof(g_bufFType), nullptr, false, Ctx::FileType,
                  "Add File Type Filter");
    ImGui::EndChild();

    ImGui::SameLine();

    // ----- Coluna direita: presets e lista de filtros -----
    ImGui::BeginChild("##flt_right", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY);

    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##preset", g_PresetName.c_str())) {
        if (ImGui::IsWindowAppearing()) ScanPresets();
        for (size_t i = 0; i < g_Presets.size(); ++i) {
            ImGui::PushID((int)i);
            const std::string& name = g_Presets[i];
            if (ImGui::Selectable(name.empty() ? "-" : name.c_str(), name == g_PresetName)) {
                g_PresetName = name;
                if (!name.empty()) {
                    std::vector<FilterRow> loaded;
                    std::wstring path = JoinPath(ExeDir(), L"filter" + ToW(name) + L".csv");
                    if (ImportFiltersFromFile(path, loaded)) {
                        g_Filters = loaded;
                        g_FiltersDirty = true;
                    } else {
                        g_Msg = { Tr("Error"), Tr("Filter file could not be read."), {} };
                        g_OpenMsg = true;
                    }
                }
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }

    float btnW = (ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().ItemSpacing.x) / 3.0f;
    if (ImGui::Button(Tr("Import Filter"), ImVec2(btnW, 0))) g_Pending = Pending::ImportFilter;
    ImGui::SameLine();
    if (ImGui::Button(Tr("Export Filter"), ImVec2(btnW, 0))) g_Pending = Pending::ExportFilter;
    ImGui::SameLine();
    if (ImGui::Button(Tr("Delete Filter"), ImVec2(btnW, 0))) {
        g_Filters.erase(std::remove_if(g_Filters.begin(), g_Filters.end(),
                                       [](const FilterRow& f) { return f.selected; }),
                        g_Filters.end());
        g_FiltersDirty = true;
    }

    const ImGuiTableFlags tflags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                   ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable;
    if (ImGui::BeginTable("##filters", 4, tflags, ImVec2(0, 230.0f * g_Scale))) {
        ImGui::TableSetupColumn(Tr("Enabled"), ImGuiTableColumnFlags_WidthFixed, 70.0f * g_Scale);
        ImGui::TableSetupColumn(Tr("Context"), ImGuiTableColumnFlags_WidthFixed, 120.0f * g_Scale);
        ImGui::TableSetupColumn(Tr("Type"), ImGuiTableColumnFlags_WidthFixed, 160.0f * g_Scale);
        ImGui::TableSetupColumn(Tr("String"), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();

        for (size_t i = 0; i < g_Filters.size(); ++i) {
            FilterRow& f = g_Filters[i];
            ImGui::PushID((int)i);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            if (ImGui::Checkbox("##en", &f.enabled)) g_FiltersDirty = true;

            ImGui::TableSetColumnIndex(1);
            if (ImGui::Selectable(Tr(CtxUiKey(f.ctx)), f.selected,
                                  ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) {
                if (ImGui::GetIO().KeyCtrl) {
                    f.selected = !f.selected;
                } else {
                    for (auto& o : g_Filters) o.selected = false;
                    f.selected = true;
                }
            }
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(f.mode == Mode::Required ? Tr("Required") : Tr(ModeKey(f.mode)));
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(ToU8(f.value).c_str());
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
    ImGui::EndChild();
}

void DrawFileOps(float footerH) {
    ImGui::BeginChild("##grp_files", ImVec2(0, -(footerH + ImGui::GetStyle().ItemSpacing.y)),
                      ImGuiChildFlags_Borders);
    ImGui::SeparatorText(Tr("File Operations"));

    const bool searching = g_SearchRunning;
    const bool copying = g_CopyRunning;

    // ----- Linha 1: pesquisa e cabeçalho da lista -----
    if (ImGui::Button(searching ? Tr("Cancel Search") : Tr("Search Files"))) {
        if (searching) g_SearchCancel = true;
        else StartSearch();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(g_Headers.empty());
    ImGui::Checkbox("##hdr_enable", &g_HeaderEnabled);
    ImGui::EndDisabled();
    if (g_Headers.empty()) g_HeaderEnabled = false;
    ImGui::SameLine();
    ImGui::TextUnformatted(Tr("Choose file list header"));
    ImGui::SameLine();
    ImGui::BeginDisabled(!g_HeaderEnabled);
    ImGui::SetNextItemWidth(220.0f * g_Scale);
    std::string previewU8 = (g_HeaderIdx >= 0 && g_HeaderIdx < (int)g_Headers.size())
                                ? ToU8(g_Headers[g_HeaderIdx]) : std::string();
    if (ImGui::BeginCombo("##hdr", previewU8.c_str())) {
        for (int i = 0; i < (int)g_Headers.size(); ++i) {
            if (ImGui::Selectable(ToU8(g_Headers[i]).c_str(), i == g_HeaderIdx)) {
                g_HeaderIdx = i;
                g_FiltersDirty = true;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();

    // ----- Linha 2: seleção, progresso e ações à direita -----
    ImGui::BeginDisabled(searching || copying || g_Visible.empty());
    if (ImGui::Button(Tr("Select all"))) {
        for (size_t idx : g_Visible) g_AllFiles[idx].copy = true;
    }
    ImGui::SameLine();
    if (ImGui::Button(Tr("Deselect all"))) {
        for (size_t idx : g_Visible) g_AllFiles[idx].copy = false;
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (searching) {
        float pulse = (float)std::fmod(ImGui::GetTime(), 1.0);
        ImGui::ProgressBar(pulse, ImVec2(220.0f * g_Scale, 0), Tr("Searching...")); 
    } else if (copying) {
        unsigned long long done = g_CopyDoneBytes.load();
        float frac = g_CopyTotalBytes ? (float)((double)done / (double)g_CopyTotalBytes) : 0.0f;
        std::string overlay = Fmt(Tr("Copying file %d of %d"), g_CopyIndex.load(), (int)g_CopyItems.size());
        ImGui::ProgressBar(std::min(frac, 1.0f), ImVec2(220.0f * g_Scale, 0), overlay.c_str());
        ImGui::SameLine();
        if (ImGui::Button(Tr("Cancel Copy"))) g_CopyCancelFlag = TRUE;
    }

    // Lado direito: filtrados + avisos + exportar
    const char* lblFiltered = Tr("show filtered warnings");
    const char* lblWarn = Tr("Show Warnings");
    const char* lblExport = Tr("Export To Target");
    float spacing = ImGui::GetStyle().ItemSpacing.x;
    float chkW = ImGui::GetFrameHeight();
    float rightW = chkW + spacing + ImGui::CalcTextSize(lblFiltered).x + spacing +
                   ButtonWidthFor(lblWarn) + spacing + ButtonWidthFor(lblExport);
    float targetX = ImGui::GetWindowContentRegionMax().x - rightW;
    if (targetX > ImGui::GetCursorPosX()) ImGui::SameLine(targetX);
    else ImGui::SameLine();

    if (ImGui::Checkbox("##show_filtered", &g_ShowFiltered)) { /* só atualiza a exibição */ }
    ImGui::SameLine();
    ImGui::TextUnformatted(lblFiltered);
    ImGui::SameLine();
    if (ImGui::Button(lblWarn)) {
        if (g_Warnings.empty() && (!g_ShowFiltered || g_FilteredWarnings.empty())) {
            g_Msg = { Tr("Warnings"), Tr("No warnings were generated."), {} };
            g_OpenMsg = true;
        } else {
            g_OpenWarn = true;
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(searching || copying);
    if (ImGui::Button(lblExport)) StartExportRequest();
    ImGui::EndDisabled();

    // ----- Tabela de arquivos -----
    const ImGuiTableFlags tflags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                                   ImGuiTableFlags_Resizable | ImGuiTableFlags_Sortable |
                                   ImGuiTableFlags_SizingStretchProp;
    if (ImGui::BeginTable("##files", 4, tflags, ImVec2(0, 0))) {
        ImGui::TableSetupColumn(Tr("Copy"), ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort,
                                60.0f * g_Scale, 0);
        ImGui::TableSetupColumn(Tr("File Name"), ImGuiTableColumnFlags_PreferSortDescending, 2.0f, 1);
        ImGui::TableSetupColumn(Tr("Folder Path"), ImGuiTableColumnFlags_PreferSortDescending, 5.0f, 2);
        ImGui::TableSetupColumn(Tr("Type"), ImGuiTableColumnFlags_WidthFixed, 90.0f * g_Scale, 3);
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();

        if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs()) {
            if (specs->SpecsDirty) {
                if (specs->SpecsCount > 0) {
                    g_SortCol = (int)specs->Specs[0].ColumnUserID;
                    g_SortAsc = (specs->Specs[0].SortDirection == ImGuiSortDirection_Ascending);
                } else {
                    g_SortCol = 0;
                }
                SortVisible();
                specs->SpecsDirty = false;
            }
        }

        ImGuiListClipper clip;
        clip.Begin((int)g_Visible.size());
        while (clip.Step()) {
            for (int row = clip.DisplayStart; row < clip.DisplayEnd; ++row) {
                FileEntry& e = g_AllFiles[g_Visible[row]];
                ImGui::PushID(row);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::Checkbox("##copy", &e.copy);
                ImGui::TableSetColumnIndex(1);
                ImGui::TextUnformatted(ToU8(e.name).c_str());
                ImGui::TableSetColumnIndex(2);
                ImGui::TextUnformatted(ToU8(e.folder).c_str());
                ImGui::TableSetColumnIndex(3);
                ImGui::TextUnformatted(ToU8(e.ext).c_str());
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

std::string BuildStatus() {
    if (g_SearchRunning) return Fmt(Tr("Searching... Files found: %ld"), (long)g_SearchFound.load());
    if (g_MsgKey) return Tr(g_MsgKey);
    if (!g_AllFiles.empty()) {
        std::string s = Fmt(Tr("Files found: %d / %zu"), (int)g_Visible.size(),
                            (unsigned long long)g_AllFiles.size());
        size_t vis = g_Warnings.size(), hid = g_FilteredWarnings.size();
        if (vis || hid) {
            s += std::string(" | ") + Tr("Warnings:") + " " + std::to_string(vis);
            if (hid) s += " (" + std::to_string(hid) + " " + Tr("filtered") + ")";
        }
        return s;
    }
    return (Trim(ToW(g_bufSearch)).empty()) ? Tr("Operate the program from top to bottom, begin by choosing a folder.")
                                            : Tr("Ready.");
}

void DrawFooter(float h) {
    const bool warnVisible = !g_Warnings.empty() || (g_ShowFiltered && !g_FilteredWarnings.empty());
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float comboW = 140.0f * g_Scale;
    float statusW = ImGui::GetContentRegionAvail().x - 2 * comboW - 2 * spacing;
    if (statusW < 50.0f * g_Scale) statusW = 50.0f * g_Scale;

    ImVec4 bg = warnVisible ? WarnColor() : ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, bg);
    if (warnVisible) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    ImGui::BeginChild("##status", ImVec2(statusW, h), ImGuiChildFlags_Borders);
    std::string status = BuildStatus();
    // Centraliza o texto verticalmente dentro da barra.
    float textY = (h - ImGui::GetTextLineHeight()) * 0.5f - ImGui::GetStyle().ChildBorderSize;
    if (textY > 0.0f) ImGui::SetCursorPosY(textY);
    ImGui::TextUnformatted(status.c_str());
    ImGui::EndChild();
    if (warnVisible) ImGui::PopStyleColor();
    ImGui::PopStyleColor();

    ImGui::SameLine();
    ImGui::SetNextItemWidth(comboW);
    if (ImGui::BeginCombo("##lang", kLangs[g_LangIdx])) {
        for (int i = 0; i < 3; ++i) {
            if (ImGui::Selectable(kLangs[i], i == g_LangIdx)) {
                g_LangIdx = i;
                g_Lang = kLangs[i];
                g_LangUserSet = true;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(comboW);
    if (ImGui::BeginCombo("##theme", g_DarkTheme ? Tr("Dark") : Tr("Light"))) {
        if (ImGui::Selectable(Tr("Light"), !g_DarkTheme)) { g_DarkTheme = false; g_ThemeUserSet = true; ApplyTheme(); }
        if (ImGui::Selectable(Tr("Dark"), g_DarkTheme)) { g_DarkTheme = true; g_ThemeUserSet = true; ApplyTheme(); }
        ImGui::EndCombo();
    }
}

void DrawPopups() {
    // ----- Confirmação de exportação -----
    if (g_OpenConfirm) { ImGui::OpenPopup("##confirm"); g_OpenConfirm = false; }
    if (ImGui::BeginPopupModal("##confirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(Tr("Confirm Export"));
        ImGui::Separator();
        ImGui::TextUnformatted(g_ConfirmText.c_str());
        ImGui::Spacing();
        if (ImGui::Button(Tr("Yes"), ImVec2(120.0f * g_Scale, 0))) {
            ImGui::CloseCurrentPopup();
            BeginCopy();
        }
        ImGui::SameLine();
        if (ImGui::Button(Tr("No"), ImVec2(120.0f * g_Scale, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // ----- Mensagem genérica -----
    if (g_OpenMsg) { ImGui::OpenPopup("##message"); g_OpenMsg = false; }
    if (ImGui::BeginPopupModal("##message", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(g_Msg.title.c_str());
        ImGui::Separator();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 34.0f);
        ImGui::TextUnformatted(g_Msg.body.c_str());
        ImGui::PopTextWrapPos();
        if (!g_Msg.list.empty()) {
            ImGui::Spacing();
            ImGui::BeginChild("##errs", ImVec2(560.0f * g_Scale, 160.0f * g_Scale), ImGuiChildFlags_Borders);
            for (const auto& s : g_Msg.list) ImGui::TextUnformatted(s.c_str());
            ImGui::EndChild();
        }
        ImGui::Spacing();
        if (ImGui::Button(Tr("Close"), ImVec2(120.0f * g_Scale, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // ----- Janela de avisos -----
    if (g_OpenWarn) { ImGui::OpenPopup("##warnings"); g_OpenWarn = false; }
    ImGui::SetNextWindowSize(ImVec2(680.0f * g_Scale, 440.0f * g_Scale), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("##warnings", nullptr, ImGuiWindowFlags_NoResize)) {
        const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
        const ImGuiTableFlags tflags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                                       ImGuiTableFlags_Resizable;
        if (ImGui::BeginTable("##warn_tbl", 3, tflags, ImVec2(0, -footer))) {
            ImGui::TableSetupColumn(Tr("Warning"), ImGuiTableColumnFlags_WidthFixed, 90.0f * g_Scale);
            ImGui::TableSetupColumn(Tr("File Name"), ImGuiTableColumnFlags_WidthStretch, 2.0f);
            ImGui::TableSetupColumn(Tr("Folder Path"), ImGuiTableColumnFlags_WidthStretch, 3.0f);
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableHeadersRow();

            auto row = [&](bool missing, const std::wstring& name, const std::wstring& folder) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextUnformatted(missing ? Tr("Missing") : Tr("Duplicate"));
                ImGui::TableSetColumnIndex(1);
                ImGui::TextUnformatted(ToU8(name).c_str());
                ImGui::TableSetColumnIndex(2);
                ImGui::TextUnformatted(ToU8(folder).c_str());
            };
            auto emit = [&](const WarningGroup& g) {
                if (g.missing) row(true, g.name, L"");
                else for (const auto& f : g.folders) row(false, g.name, f);
            };
            for (const auto& g : g_Warnings) emit(g);
            if (g_ShowFiltered) for (const auto& g : g_FilteredWarnings) emit(g);
            ImGui::EndTable();
        }

        if (ImGui::Button(Tr("Export to CSV"), ImVec2(160.0f * g_Scale, 0))) g_Pending = Pending::ExportWarnings;
        ImGui::SameLine();
        if (ImGui::Button(Tr("Close"), ImVec2(120.0f * g_Scale, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void DrawMainWindow() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    const ImGuiWindowFlags wflags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::Begin("##main", nullptr, wflags);

    // Barra de status mais alta (1,6x a altura de um campo) para o texto caber com folga.
    const float footerH = ImGui::GetFrameHeight() * 1.6f;
    const bool locked = g_CopyRunning.load();
    const bool busy = g_SearchRunning.load() || locked;

    // Pastas e filtros ficam bloqueados enquanto copia (e enquanto busca, para
    // não alterar a origem no meio da varredura).
    ImGui::BeginDisabled(busy);
    DrawFolderOps();
    ImGui::EndDisabled();

    ImGui::BeginDisabled(locked);
    DrawFilterConfig();
    ImGui::EndDisabled();

    DrawFileOps(footerH);
    DrawFooter(footerH);
    ImGui::End();
}

// Executa diálogos e ações pendentes fora do quadro do ImGui.
void RunPendingActions() {
    Pending p = g_Pending;
    g_Pending = Pending::None;
    switch (p) {
        case Pending::SearchFolder: {
            std::wstring path = PickPath(false, true, nullptr, nullptr);
            if (!path.empty()) CopyToBuf(g_bufSearch, sizeof(g_bufSearch), ToU8(path));
            break;
        }
        case Pending::TargetFolder: {
            std::wstring path = PickPath(false, true, nullptr, nullptr);
            if (!path.empty()) CopyToBuf(g_bufTarget, sizeof(g_bufTarget), ToU8(path));
            break;
        }
        case Pending::FileList: {
            std::wstring path = PickPath(false, false, L"CSV Files", L"*.csv");
            if (!path.empty()) CopyToBuf(g_bufFileList, sizeof(g_bufFileList), ToU8(path));
            break;
        }
        case Pending::ImportFilter: {
            std::wstring path = PickPath(false, false, L"CSV Filter File", L"*.csv");
            if (!path.empty()) {
                std::vector<FilterRow> loaded;
                if (ImportFiltersFromFile(path, loaded)) {
                    g_Filters = loaded;
                    g_FiltersDirty = true;
                } else {
                    g_Msg = { Tr("Error"), Tr("Filter file could not be read."), {} };
                    g_OpenMsg = true;
                }
            }
            break;
        }
        case Pending::ExportFilter: {
            std::wstring path = PickPath(true, false, L"CSV Filter File", L"*.csv");
            if (!path.empty()) {
                if (ExportFiltersToFile(path)) {
                    g_Msg = { Tr("Info"), Tr("Export Successful."), {} };
                } else {
                    g_Msg = { Tr("Export Filter Error"), Tr("Error opening file."), {} };
                }
                g_OpenMsg = true;
            }
            break;
        }
        case Pending::ExportWarnings: {
            std::wstring path = PickPath(true, false, L"CSV Files", L"*.csv");
            if (!path.empty()) {
                if (SaveWarningsCsv(path)) {
                    g_Msg = { Tr("Info"), std::string(Tr("Export Successful.")) + "\n" + ToU8(path), {} };
                } else {
                    g_Msg = { Tr("Export Error"), Tr("Error opening file for export."), {} };
                }
                g_OpenMsg = true;
            }
            break;
        }
        default: break;
    }
}

// =============================================================================
//  Direct3D 11
// =============================================================================

ID3D11Device* g_pd3dDevice = nullptr;
ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;
IDXGISwapChain* g_pSwapChain = nullptr;
bool g_SwapChainOccluded = false;
UINT g_ResizeWidth = 0, g_ResizeHeight = 0;
ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;

void CreateRenderTarget() {
    ID3D11Texture2D* backBuffer = nullptr;
    g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
    if (backBuffer) {
        g_pd3dDevice->CreateRenderTargetView(backBuffer, nullptr, &g_mainRenderTargetView);
        backBuffer->Release();
    }
}

void CleanupRenderTarget() {
    if (g_mainRenderTargetView) { g_mainRenderTargetView->Release(); g_mainRenderTargetView = nullptr; }
}

void CleanupDeviceD3D() {
    CleanupRenderTarget();
    if (g_pSwapChain) { g_pSwapChain->Release(); g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = nullptr; }
}

bool CreateDeviceD3D(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT createDeviceFlags = 0;
    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL levels[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    HRESULT res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createDeviceFlags,
                                                levels, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain,
                                                &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res == DXGI_ERROR_UNSUPPORTED) {  // GPU sem suporte: usa renderizador por software (WARP)
        res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, createDeviceFlags,
                                            levels, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain,
                                            &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    }
    if (res != S_OK) return false;
    CreateRenderTarget();
    return true;
}

// =============================================================================
//  Fontes e escala de DPI
// =============================================================================

void SetupFonts() {
    ImGuiIO& io = ImGui::GetIO();
    const float size = 18.0f * g_Scale;

    // Segoe UI do próprio Windows (sempre presente). Cobre acentos PT-BR/FR.
    static const ImWchar ranges[] = {
        0x0020, 0x00FF,   // Latin-1 (á, ã, ç, é, ô, «, », ...)
        0x0100, 0x017F,   // Latin Extended-A (œ, Œ, ...)
        0x2010, 0x205E,   // pontuação geral (’, “, ”, –, —, …)
        0x20AC, 0x20AC,   // €
        0,
    };
    static std::string fontData;
    wchar_t winDir[MAX_PATH];
    GetWindowsDirectoryW(winDir, MAX_PATH);
    std::wstring fontPath = JoinPath(winDir, L"Fonts\\segoeui.ttf");
    if (ReadAllBytes(fontPath, fontData) && !fontData.empty()) {
        ImFontConfig cfg;
        cfg.FontDataOwnedByAtlas = false;  // os bytes ficam em fontData (static)
        io.Fonts->AddFontFromMemoryTTF(&fontData[0], (int)fontData.size(), size, &cfg, ranges);
    } else {
        ImFontConfig cfg;
        cfg.SizePixels = size;
        io.Fonts->AddFontDefault(&cfg);
    }
}

// =============================================================================
//  Janela (Win32)
// =============================================================================

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) return true;

    switch (msg) {
        case WM_SIZE:
            if (wParam != SIZE_MINIMIZED) {
                g_ResizeWidth = (UINT)LOWORD(lParam);
                g_ResizeHeight = (UINT)HIWORD(lParam);
            }
            return 0;
        case WM_SYSCOMMAND:
            if ((wParam & 0xfff0) == SC_KEYMENU) return 0;  // desativa o menu do Alt
            break;
        case WM_GETMINMAXINFO: {
            MINMAXINFO* mmi = (MINMAXINFO*)lParam;
            mmi->ptMinTrackSize.x = (LONG)(880 * g_Scale);
            mmi->ptMinTrackSize.y = (LONG)(620 * g_Scale);
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

}  // namespace

// =============================================================================
//  Entrada do programa
// =============================================================================

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    // DPI real (per-monitor) e escala da interface
    ImGui_ImplWin32_EnableDpiAwareness();
    {
        HDC dc = GetDC(nullptr);
        g_Scale = GetDeviceCaps(dc, LOGPIXELSY) / 96.0f;
        ReleaseDC(nullptr, dc);
    }

    InitTranslations();
    LoadSettings();
    if (!g_LangUserSet) DetectSystemLanguage();     // idioma do sistema (padrão: inglês)
    if (!g_ThemeUserSet) g_DarkTheme = SystemPrefersDarkTheme();  // tema do Windows
    ScanPresets();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = L"SeparatrrrWindow";
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hIconSm = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowW(wc.lpszClassName, L"Separatrrr", WS_OVERLAPPEDWINDOW, 100, 100,
                              (int)(980 * g_Scale), (int)(820 * g_Scale), nullptr, nullptr, hInstance, nullptr);
    g_hWnd = hwnd;

    if (!CreateDeviceD3D(hwnd)) {
        CleanupDeviceD3D();
        UnregisterClassW(wc.lpszClassName, hInstance);
        CoUninitialize();
        return 1;
    }

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    // Dear ImGui
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // não cria imgui.ini (fica tudo no próprio .exe/ini)
    SetupFonts();
    ImGui::GetStyle().ScaleAllSizes(g_Scale);
    ApplyTheme();

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    const ImVec4 clearColor(0.10f, 0.10f, 0.10f, 1.00f);
    bool done = false;
    while (!done) {
        MSG msg;
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;

        if (g_SwapChainOccluded && g_pSwapChain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) {
            Sleep(10);
            continue;
        }
        g_SwapChainOccluded = false;

        if (g_ResizeWidth != 0 && g_ResizeHeight != 0) {
            CleanupRenderTarget();
            g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ResizeWidth = g_ResizeHeight = 0;
            CreateRenderTarget();
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        // Estado assíncrono: fim da busca e da cópia
        if (g_SearchRunning && g_SearchDone) MergeSearchResults();
        if (g_CopyRunning && g_CopyDone) FinishCopy();
        SyncFileListHeaders();
        if (g_FiltersDirty && !g_SearchRunning) RebuildView();

        DrawMainWindow();
        DrawPopups();

        ImGui::Render();
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        const float clear[4] = { clearColor.x, clearColor.y, clearColor.z, clearColor.w };
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        HRESULT hr = g_pSwapChain->Present(1, 0);  // vsync
        g_SwapChainOccluded = (hr == DXGI_STATUS_OCCLUDED);

        // Diálogos nativos rodam depois do quadro (sem laço aninhado no ImGui)
        RunPendingActions();
    }

    // Encerra threads de trabalho antes de sair
    if (g_SearchRunning && g_SearchThread) {
        g_SearchCancel = true;
        WaitForSingleObject(g_SearchThread, INFINITE);
        CloseHandle(g_SearchThread);
    }
    if (g_CopyRunning && g_CopyThread) {
        g_CopyCancelFlag = TRUE;
        WaitForSingleObject(g_CopyThread, INFINITE);
        CloseHandle(g_CopyThread);
    }

    SaveSettings();

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, hInstance);
    CoUninitialize();
    return 0;
}
