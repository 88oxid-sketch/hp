#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WINDOWS_UTF8
#define STBIW_WINDOWS_UTF8
#include <stb_image.h>
#include <stb_image_write.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <GLFW/glfw3.h>
#include <portable-file-dialogs.h>
#include <thread>
#include "skin.hpp"

static Mesh mesh;
static Image source, preview, original;
static std::string objName, texName, status = "Перетягніть у вікно OBJ і текстуру";
static std::atomic<bool> busy{false}, ready{false};
static std::atomic<float> progress{0};
static bool dirty = true;
static std::thread worker;
static std::string workerMsg;

static void load(const std::string& path) {
    if (busy) return;
    std::string ext = std::filesystem::u8path(path).extension().u8string();
    for (auto& c : ext) c = (char)std::tolower((unsigned char)c);
    std::string name = std::filesystem::u8path(path).filename().u8string();
    try {
        if (ext == ".obj") {
            mesh = loadObj(path);
            objName = name;
        } else {
            int w, h, n;
            uint8_t* d = stbi_load(path.c_str(), &w, &h, &n, 3);
            if (!d) throw std::runtime_error("Не вдалося прочитати зображення");
            source = {w, h, std::vector<uint8_t>(d, d + (size_t)w * h * 3)};
            stbi_image_free(d);
            texName = name;
        }
        status = "Завантажено: " + name;
        dirty = true;
    } catch (const std::exception& e) { status = e.what(); }
}

// out порожній: рахуємо превʼю; інакше повний експорт у файл
static void start(Params p, int previewSize, std::string out) {
    if (worker.joinable()) worker.join();
    busy = true; progress = 0;
    if (out.empty()) {
        float k = (float)previewSize / p.size;
        p.radius *= k;
        p.fineRadius *= k;
        p.dilation = (int)std::ceil(p.dilation * k);
        p.size = previewSize;
    }
    worker = std::thread([p, out] {
        try {
            Image r = highPass(source, mesh, p, progress);
            if (out.empty()) {
                preview = std::move(r);
                original = {p.size, p.size, std::vector<uint8_t>(preview.px.size())};
                for (int y = 0; y < p.size; ++y)
                    for (int x = 0; x < p.size; ++x) {
                        float c[3];
                        sample(source, {x + .5f, y + .5f}, p.size, c);
                        for (int i = 0; i < 3; ++i) original.px[((size_t)y * p.size + x) * 3 + i] = (uint8_t)c[i];
                    }
                ready = true;
                workerMsg = "Превʼю готове";
            } else {
                std::string ext = std::filesystem::u8path(out).extension().u8string();
                int ok = (ext == ".tga" || ext == ".TGA")
                    ? stbi_write_tga(out.c_str(), r.w, r.h, 3, r.px.data())
                    : stbi_write_png(out.c_str(), r.w, r.h, 3, r.px.data(), r.w * 3);
                workerMsg = ok ? "Збережено: " + out : "Не вдалося записати файл";
            }
        } catch (const std::bad_alloc&) { workerMsg = "Недостатньо оперативної памʼяті"; }
          catch (const std::exception& e) { workerMsg = e.what(); }
        busy = false;
    });
}

static void exportSkin(Params p, Skin s, std::string dir) {
    if (worker.joinable()) worker.join();
    busy = true; progress = 0;
    p.mono = true;
    worker = std::thread([p, s, dir] {
        try {
            auto root = std::filesystem::u8path(dir);
            auto file = [&](const char* n) { return (root / n).u8string(); };
            Image hp = highPass(source, mesh, p, progress);
            bool ok = stbi_write_png(file("albedo_highpass.png").c_str(), hp.w, hp.h, 3, hp.px.data(), hp.w * 3) != 0;
            Maps m = skinMaps(mesh, hp, s, p.dilation, progress);
            hp.px = {};
            const int S = m.size;
            const size_t N = (size_t)S * S;
            {
                std::vector<uint16_t> d(N);
                for (size_t i = 0; i < N; ++i)
                    d[i] = (uint16_t)std::clamp(32768 + m.h[i] / RANGE * 32767, 0.f, 65535.f);
                ok &= writeTiff16(root / "displacement16.tif", S, S, d);
            }
            std::vector<uint8_t> g(N);
            auto gray = [&](const char* n) { ok &= stbi_write_png(file(n).c_str(), S, S, 1, g.data(), S) != 0; };
            for (size_t i = 0; i < N; ++i) g[i] = u8(255 + std::min(m.h[i], 0.f) / .12f * 255);
            gray("cavity.png");
            g = std::move(m.pore); gray("pores_mask.png");
            g = std::move(m.furrow); gray("furrows_mask.png");
            std::vector<uint8_t> n(N * 3);
            for (int y = 0; y < S; ++y)
                for (int x = 0; x < S; ++x) {
                    size_t i = (size_t)y * S + x;
                    float k = .5f / m.mmPerPx;
                    float dx = (m.h[x < S - 1 ? i + 1 : i] - m.h[x ? i - 1 : i]) * k;
                    float dy = (m.h[y < S - 1 ? i + S : i] - m.h[y ? i - S : i]) * k;
                    float l = std::sqrt(dx * dx + dy * dy + 1);
                    n[i * 3] = u8(127.5f - dx / l * 127.5f);
                    n[i * 3 + 1] = u8(127.5f + dy / l * 127.5f);
                    n[i * 3 + 2] = u8(127.5f + 127.5f / l);
                }
            ok &= stbi_write_png(file("normal.png").c_str(), S, S, 3, n.data(), S * 3) != 0;
            char info[160];
            std::snprintf(info, sizeof info, "Карти збережено. 1 px = %.3f мм%s", m.mmPerPx,
                          m.mmPerPx > .12f ? " (замало для дрібних пор)" : "");
            workerMsg = ok ? info : "Не вдалося записати деякі файли";
        } catch (const std::bad_alloc&) { workerMsg = "Недостатньо оперативної памʼяті"; }
          catch (const std::exception& e) { workerMsg = e.what(); }
        busy = false;
    });
}

static void upload(GLuint tex, const Image& im) {
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, im.w, im.h, 0, GL_RGB, GL_UNSIGNED_BYTE, im.px.data());
}

static void style() {
    ImGui::StyleColorsDark();
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowPadding = {18, 16}; s.FramePadding = {10, 7}; s.ItemSpacing = {10, 10};
    s.FrameRounding = 5; s.GrabRounding = 5; s.WindowBorderSize = 0;
    ImVec4 accent{.20f, .55f, .53f, 1}, hover{.26f, .66f, .63f, 1};
    s.Colors[ImGuiCol_WindowBg] = {.13f, .14f, .16f, 1};
    s.Colors[ImGuiCol_FrameBg] = {.20f, .22f, .25f, 1};
    s.Colors[ImGuiCol_Button] = accent; s.Colors[ImGuiCol_ButtonHovered] = hover;
    s.Colors[ImGuiCol_SliderGrab] = accent; s.Colors[ImGuiCol_SliderGrabActive] = hover;
    s.Colors[ImGuiCol_CheckMark] = hover; s.Colors[ImGuiCol_PlotHistogram] = accent;
}

int main() {
    if (!glfwInit()) return 1;
    GLFWwindow* win = glfwCreateWindow(1360, 860, "SeamPass", nullptr, nullptr);
    if (!win) return 1;
    glfwMakeContextCurrent(win);
    glfwSwapInterval(1);
    glfwSetDropCallback(win, [](GLFWwindow*, int n, const char** p) { for (int i = 0; i < n; ++i) load(p[i]); });

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    for (const char* f : {"C:/Windows/Fonts/segoeui.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                          "/System/Library/Fonts/Supplemental/Arial.ttf"})
        if (std::filesystem::exists(f)) {
            io.Fonts->AddFontFromFileTTF(f, 18, nullptr, io.Fonts->GetGlyphRangesCyrillic());
            break;
        }
    style();
    ImGui_ImplGlfw_InitForOpenGL(win, true);
    ImGui_ImplOpenGL3_Init("#version 150");

    GLuint tex[3];
    glGenTextures(3, tex);
    Skin skin;
    bool showSwatch = false;
    Params p;
    int sizeSel = 0, prevSel = 0;
    bool seams = true, showSource = false, hasPreview = false;
    float zoom = 1;
    ImVec2 pan{0, 0};

    while (!glfwWindowShouldClose(win)) {
        glfwPollEvents();
        if (ready.exchange(false)) { upload(tex[0], preview); upload(tex[1], original); hasPreview = true; }
        if (!busy && worker.joinable()) { worker.join(); status = workerMsg; }
        bool loaded = !mesh.tris.empty() && !source.px.empty();
        const int prevSize = prevSel ? 2048 : 1024;

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImVec2 ds = io.DisplaySize;
        auto fixed = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove;

        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({340, ds.y});
        ImGui::Begin("panel", nullptr, fixed);
        ImGui::BeginDisabled(busy);
        ImGui::SeparatorText("Файли");
        if (ImGui::Button("Відкрити модель OBJ", {-1, 0})) {
            auto r = pfd::open_file("Модель", "", {"OBJ", "*.obj"}).result();
            if (!r.empty()) load(r[0]);
        }
        ImGui::TextDisabled("%s", objName.empty() ? "Модель не вибрана" : objName.c_str());
        if (ImGui::Button("Відкрити текстуру", {-1, 0})) {
            auto r = pfd::open_file("Albedo", "", {"Зображення", "*.jpg *.jpeg *.png *.bmp *.tga"}).result();
            if (!r.empty()) load(r[0]);
        }
        ImGui::TextDisabled("%s", texName.empty() ? "Текстура не вибрана" : texName.c_str());
        ImGui::EndDisabled();

        ImGui::SeparatorText("High-pass");
        ImGui::PushItemWidth(170);
        dirty |= ImGui::Combo("Роздільність", &sizeSel, "8K (8192)\00016K (16384)\0");
        p.size = sizeSel ? 16384 : 8192;
        if (ImGui::Button("Пресет: шкіра", {-1, 0})) {
            float k = p.size / 8192.f;
            p.fineRadius = 8 * k; p.radius = 64 * k;
            p.fineGain = 1.2f; p.midGain = .6f; p.limit = 32; p.strength = 1; p.mono = true;
            dirty = true;
        }
        dirty |= ImGui::SliderFloat("Пори, px", &p.fineRadius, 2, 64, "%.0f", ImGuiSliderFlags_Logarithmic);
        dirty |= ImGui::SliderFloat("Сила пор", &p.fineGain, 0, 3, "%.2f");
        dirty |= ImGui::SliderFloat("Середні, px", &p.radius, 8, 512, "%.0f", ImGuiSliderFlags_Logarithmic);
        dirty |= ImGui::SliderFloat("Сила середніх", &p.midGain, 0, 3, "%.2f");
        dirty |= ImGui::SliderFloat("Межа плям", &p.limit, 8, 127, "%.0f");
        dirty |= ImGui::SliderInt("Dilation, px", &p.dilation, 0, 128);
        dirty |= ImGui::SliderFloat("Загальна сила", &p.strength, .25f, 4, "%.2f");
        dirty |= ImGui::Checkbox("Чорно-білий", &p.mono);
        ImGui::SeparatorText("Перегляд");
        dirty |= ImGui::Combo("Превʼю", &prevSel, "1024\0002048\0");
        ImGui::PopItemWidth();
        ImGui::Checkbox("Показувати UV-шви", &seams);
        ImGui::Checkbox("Показати оригінал (або Space)", &showSource);
        if (!mesh.tris.empty())
            ImGui::TextDisabled("Островів: %d, швів: %d", (int)mesh.islandTris.size(), mesh.seams);
        ImGui::Spacing();
        ImGui::BeginDisabled(!loaded || busy);
        if (ImGui::Button("Експортувати карту", {-1, 44})) {
            auto out = pfd::save_file("Зберегти high-pass", "highpass.png", {"PNG", "*.png", "TGA (швидше)", "*.tga"}).result();
            if (!out.empty()) { status = "Експорт..."; start(p, prevSize, out); }
        }
        ImGui::EndDisabled();
        ImGui::SeparatorText("Мікрорельєф шкіри");
        ImGui::PushItemWidth(150);
        bool changed = ImGui::Combo("Стать", &skin.male, "Жіноча\0Чоловіча\0");
        changed |= ImGui::SliderFloat("Вік", &skin.age, 10, 90, "%.0f");
        changed |= ImGui::SliderFloat("Пори", &skin.pores, 0, 3);
        changed |= ImGui::SliderFloat("Борозенки", &skin.furrows, 0, 3);
        ImGui::SliderFloat("Вплив albedo", &skin.albedo, 0, 2);
        ImGui::InputFloat("Габарит, мм", &skin.sizeMm, 10, 100, "%.0f");
        skin.sizeMm = std::max(skin.sizeMm, 1.f);
        ImGui::PopItemWidth();
        if (ImGui::Button("Зразок 10×10 мм", {-1, 0}) || (changed && showSwatch)) {
            upload(tex[2], swatch(skin));
            showSwatch = true;
        }
        if (showSwatch && ImGui::Button("Повернутися до карти", {-1, 0})) showSwatch = false;
        ImGui::BeginDisabled(!loaded || busy);
        if (ImGui::Button("Експорт карт для ZBrush", {-1, 44})) {
            auto dir = pfd::select_folder("Папка для карт").result();
            if (!dir.empty()) { status = "Генерація карт, це довго..."; exportSkin(p, skin, dir); }
        }
        ImGui::EndDisabled();
        if (busy) ImGui::ProgressBar(progress, {-1, 0});
        ImGui::TextWrapped("%s", status.c_str());
        ImGui::End();

        // Перераховуємо превʼю, коли повзунок відпущено
        if (dirty && loaded && !busy && !ImGui::IsAnyItemActive()) { dirty = false; start(p, prevSize, ""); }

        ImGui::SetNextWindowPos({340, 0});
        ImGui::SetNextWindowSize({ds.x - 340, ds.y});
        ImGui::Begin("view", nullptr, fixed | ImGuiWindowFlags_NoScrollWithMouse);
        if (showSwatch) {
            float side = std::max(100.f, std::min(ds.x - 340, ds.y) - 40);
            ImGui::Image((ImTextureID)(intptr_t)tex[2], {side, side});
        } else if (hasPreview) {
            if (ImGui::IsWindowHovered()) {
                zoom = std::clamp(zoom * std::pow(1.15f, io.MouseWheel), .2f, 32.f);
                if (ImGui::IsMouseDragging(0)) { pan.x += io.MouseDelta.x; pan.y += io.MouseDelta.y; }
                if (ImGui::IsMouseDoubleClicked(0)) { zoom = 1; pan = {0, 0}; }
            }
            float side = std::max(100.f, std::min(ds.x - 340, ds.y) - 40) * zoom;
            ImVec2 o{340 + (ds.x - 340 - side) / 2 + pan.x, (ds.y - side) / 2 + pan.y};
            ImDrawList* dl = ImGui::GetWindowDrawList();
            bool src = showSource || ImGui::IsKeyDown(ImGuiKey_Space);
            dl->AddImage((ImTextureID)(intptr_t)tex[src], o, {o.x + side, o.y + side});
            if (seams && !busy)
                for (auto& e : mesh.edges)
                    dl->AddLine({o.x + e.a.x * side, o.y + e.a.y * side}, {o.x + e.b.x * side, o.y + e.b.y * side},
                                e.mate >= 0 ? IM_COL32(255, 176, 46, 200) : IM_COL32(235, 80, 110, 200));
        } else
            ImGui::TextDisabled("Тут зʼявиться превʼю. Колесо: масштаб, перетягування: переміщення.");
        ImGui::End();

        ImGui::Render();
        int w, h;
        glfwGetFramebufferSize(win, &w, &h);
        glViewport(0, 0, w, h);
        glClearColor(.08f, .09f, .1f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(win);
    }
    if (worker.joinable()) worker.join();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwTerminate();
}
