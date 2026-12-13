// CTR Memory Engine: a window (Win32 + OpenGL) running the app's Dear ImGui interface.
#include "app.h"
#include "ui.h"

#include "backends/imgui_impl_opengl3.h"
#include "backends/imgui_impl_win32.h"
#include "imgui.h"

#include <windows.h>
#include <GL/gl.h>

#include <cstdio>
#include <filesystem>
#include <shellapi.h>
#include <string>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace
{
HGLRC g_context = nullptr;
HDC g_dc = nullptr;
int g_width = 1280, g_height = 800;

bool CreateGl(HWND hwnd)
{
    HDC dc = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    const int format = ChoosePixelFormat(dc, &pfd);
    if (format == 0 || !SetPixelFormat(dc, format, &pfd))
        return false;
    g_dc = dc;
    g_context = wglCreateContext(dc);
    return g_context && wglMakeCurrent(dc, g_context);
}

LRESULT WINAPI WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam))
        return true;
    switch (msg)
    {
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED)
        {
            g_width = LOWORD(lParam);
            g_height = HIWORD(lParam);
        }
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU)    // no ALT application menu
            return 0;
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}


// --shot: the frame just drawn (the back buffer), as a 24-bit BMP.
bool SaveShot(const std::wstring &path, int w, int h)
{
    std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
    const int row = (w * 3 + 3) & ~3;
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(ih);
    fh.bfSize = fh.bfOffBits + row * h;
    ih.biSize = sizeof(ih);
    ih.biWidth = w;
    ih.biHeight = h;        // bottom-up, as OpenGL reads it
    ih.biPlanes = 1;
    ih.biBitCount = 24;
    FILE *f = _wfopen(path.c_str(), L"wb");
    if (!f)
        return false;
    fwrite(&fh, sizeof(fh), 1, f);
    fwrite(&ih, sizeof(ih), 1, f);
    std::vector<uint8_t> line(row, 0);
    for (int y = 0; y < h; y++)
    {
        for (int x = 0; x < w; x++)
        {
            const uint8_t *p = &rgb[(static_cast<size_t>(y) * w + x) * 3];
            line[x * 3] = p[2];
            line[x * 3 + 1] = p[1];
            line[x * 3 + 2] = p[0];
        }
        fwrite(line.data(), 1, row, f);
    }
    fclose(f);
    return true;
}

VType TypeArg(const std::wstring &s)
{
    return s == L"u8" ? VType::U8 : s == L"u16" ? VType::U16 : s == L"f32" ? VType::F32 : s == L"s8" ? VType::S8
           : s == L"s16" ? VType::S16 : s == L"s32" ? VType::S32 : VType::U32;
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show)
{
    ImGui_ImplWin32_EnableDpiAwareness();
    const float scale = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance, L"APPICON");
    wc.lpszClassName = L"CTRMemoryEngine";
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"CTR Memory Engine", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                              static_cast<int>(1180 * scale), static_cast<int>(820 * scale), nullptr, nullptr, instance,
                              nullptr);
    if (!hwnd || !CreateGl(hwnd))
    {
        MessageBoxW(nullptr, L"Couldn't open a window with OpenGL.", L"CTR Memory Engine", MB_ICONERROR);
        return 1;
    }
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;       // nothing written next to the program
    Ui::Load(scale);

    App app;
    // Test/screenshot mode: --shot <file.bmp> [--tab N] [--memory ADDR] [--scan TYPE VALUE] [--watch ADDR TYPE]...
    std::wstring shot;
    {
        int argc = 0;
        wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        for (int i = 1; argv && i < argc; i++)
        {
            const std::wstring a = argv[i];
            auto next = [&]() { return i + 1 < argc ? std::wstring(argv[++i]) : std::wstring(); };
            auto num = [](const std::wstring &t) { return static_cast<uint32_t>(std::wcstoul(t.c_str(), nullptr, 0)); };
            if (a == L"--shot")
                shot = next();
            else if (a == L"--tab")
                app.test.tab = static_cast<int>(num(next()));
            else if (a == L"--nogame")
                app.test.waitForGame = false;
            else if (a == L"--find")
                app.test.find = static_cast<int>(num(next()));
            else if (a == L"--pointers")
                app.test.pointers = num(next());
            else if (a == L"--levels")
                app.test.pointerLevels = static_cast<int>(num(next()));
            else if (a == L"--line")
                app.test.line = static_cast<int>(num(next()));
            else if (a == L"--memory")
                app.test.memory = num(next());
            else if (a == L"--scan")
            {
                app.test.scan = true;
                app.test.scanType = TypeArg(next());
                const std::wstring value = next();
                app.test.scanUnknown = value == L"unknown";
                app.test.scanValue = static_cast<double>(std::wcstod(value.c_str(), nullptr));
            }
            else if (a == L"--watch")
            {
                const uint32_t va = num(next());
                app.test.watches.push_back({va, TypeArg(next())});
                app.test.watchNames.resize(app.test.watches.size());
            }
            else if (a == L"--wname" && !app.test.watchNames.empty())
                app.test.watchNames.back() = Utf8(next());
            else if (a == L"--lineid")
                app.test.lineId = Utf8(next());
            else if (a == L"--linename")
                app.test.lineName = Utf8(next());
            else if (a == L"--linedesc")
                app.test.lineDesc = Utf8(next());
            else if (a == L"--linevalue")
                app.test.lineValue = Utf8(next());
            else if (a == L"--lineatleast")
                app.test.lineAtLeast = true;
            else if (a == L"--linebit")
                app.test.lineBit = true;
            else if (a == L"--set")
            {
                const uint32_t va = num(next());
                const VType t = TypeArg(next());
                app.test.sets.push_back({va, t, Utf8(next())});
            }
            else if (a == L"--freeze")
                app.test.freeze.push_back(static_cast<int>(num(next())));
            else if (a == L"--edit")
                app.test.edit = static_cast<int>(num(next()));
            else if (a == L"--next")
                app.test.next = Utf8(next());
            else if (a == L"--findtext")
                app.test.findText = Utf8(next());
            else if (a == L"--findmode")
                app.test.findMode = static_cast<int>(num(next()));
        }
        LocalFree(argv);
        app.test.active = !shot.empty();
    }

    ImGui_ImplWin32_InitForOpenGL(hwnd);
    ImGui_ImplOpenGL3_Init();

    bool running = true;
    while (running)
    {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT)
                running = false;
        }
        if (!running)
            break;
        if (IsIconic(hwnd))
        {
            app.Tick();     // (frozen values still held)
            Sleep(10);
            continue;
        }
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        app.Frame();
        ImGui::Render();
        glViewport(0, 0, g_width, g_height);
        glClearColor(0.08f, 0.08f, 0.10f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if (!shot.empty())
        {
            static int frames = 0;
            static FILE *log = _wfopen((shot + L".log").c_str(), L"w");
            frames++;
            if (log && (frames % 30 == 1 || app.TestDone()))
                fprintf(log, "frame %d, %dx%d, test done %d: %s\n", frames, g_width, g_height, app.TestDone() ? 1 : 0,
                        app.TestState().c_str()), fflush(log);
            if (app.TestDone())
            {
                const bool saved = SaveShot(shot, g_width, g_height);
                if (log)
                    fprintf(log, "saved %d\n", saved ? 1 : 0), fclose(log);
                running = false;
            }
        }
        SwapBuffers(g_dc);
        Sleep(10);      // about 60 frames a second is plenty, and keeps the CPU free for Azahar
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(g_context);
    ReleaseDC(hwnd, g_dc);
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, instance);
    return 0;
}
