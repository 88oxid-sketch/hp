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
#include "hair.hpp"
#include "auto.hpp"

static Mesh mesh;
static Image source, preview, original;
static std::string objName, texName, status = "Перетягніть у вікно OBJ і текстуру";
static std::atomic<bool> busy{false}, ready{false};
static std::atomic<float> progress{0};
static bool dirty = true;
static int rev = 0;          // змінюється після кожного завантаження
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
        ++rev;
        status = "Завантажено: " + name;
        dirty = true;
    } catch (const std::exception& e) { status = e.what(); }
}

// out порожній: рахуємо прев'ю; інакше повний експорт у файл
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
                workerMsg = "Прев'ю готове";
            } else {
                std::string ext = std::filesystem::u8path(out).extension().u8string();
                int ok = (ext == ".tga" || ext == ".TGA")
                    ? stbi_write_tga(out.c_str(), r.w, r.h, 3, r.px.data())
                    : stbi_write_png(out.c_str(), r.w, r.h, 3, r.px.data(), r.w * 3);
                workerMsg = ok ? "Збережено: " + out : "Не вдалося записати файл";
            }
        } catch (const std::bad_alloc&) { workerMsg = "Недостатньо оперативної пам'яті"; }
          catch (const std::exception& e) { workerMsg = e.what(); }
        busy = false;
    });
}

static void exportSkin(Params p, Skin s, Face face, Hair hair, bool flipV, std::string out) {
    if (worker.joinable()) worker.join();
    busy = true; progress = 0;
    p.mono = true;
    worker = std::thread([=] {
        try {
            Image hp = highPass(source, mesh, detailParams(p), progress);
            Image mask = hair.on ? hairMask(source, hair) : Image{};
            Maps m = skinMaps(mesh, hp, source, face, s, p.dilation, mask, .08f * hair.height, progress);
            hp.px = {};
            addFolds(m, mesh, source, p, s, progress);
            const int S = m.size;
            std::vector<uint16_t> d((size_t)S * S);
            for (int y = 0; y < S; ++y)
                for (int x = 0; x < S; ++x)
                    d[(size_t)(flipV ? S - 1 - y : y) * S + x] =
                        (uint16_t)std::clamp(32768 + m.h[(size_t)y * S + x] / RANGE * 32767, 0.f, 65535.f);
            bool ok = writeTiff16(std::filesystem::u8path(out), S, S, d);
            char info[160];
            std::snprintf(info, sizeof info, "Збережено. 1 px = %.3f мм%s", m.mmPerPx,
                          m.mmPerPx > .12f ? " (замало для дрібних пор)" : "");
            workerMsg = ok ? info : "Не вдалося записати файл";
        } catch (const std::bad_alloc&) { workerMsg = "Недостатньо оперативної пам'яті"; }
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
    Face face{};
    View view;
    V3 pts[7];
    Cam cam;
    Hair hair;
    Image tinted;
    bool showHair = false;
    bool faceMode = false, flipV = false, redraw = false;
    int clicks = 0, faceRev = -1;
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
        dirty |= ImGui::Combo("Прев'ю", &prevSel, "1024\0002048\0");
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
        ImGui::SeparatorText("Шкіра для ZBrush");
        ImGui::PushItemWidth(150);
        ImGui::Combo("Стать", &skin.male, "Жіноча\0Чоловіча\0");
        ImGui::SliderFloat("Вік", &skin.age, 10, 90, "%.0f");
        ImGui::SliderFloat("Пори", &skin.pores, 0, 3);
        ImGui::SliderFloat("Борозенки", &skin.furrows, 0, 3);
        ImGui::SliderFloat("Розмір клітин", &skin.cell, .5f, 3);
        ImGui::SliderFloat("Ширина борозен", &skin.width, .5f, 3);
        ImGui::SliderFloat("Об'єм шкіри", &skin.plump, 0, 2.5f);
        ImGui::SliderFloat("Радіус складок", &skin.foldPx, 20, 400, "%.0f", ImGuiSliderFlags_Logarithmic);
        ImGui::SliderFloat("Сила складок", &skin.foldGain, 0, 4);
        ImGui::SliderFloat("Вплив albedo", &skin.albedo, 0, 2);
        ImGui::SliderFloat("Аналіз фото", &skin.analysis, 0, 1);
        ImGui::PopItemWidth();
        ImGui::BeginDisabled(!loaded || busy);
        if (ImGui::Button("Патерни зі скану (папка)", {-1, 0})) {
            auto dir = pfd::select_folder("PNG: skin, forehead, nose, cheek, lips, chin, eyelid, neck, ear").result();
            if (!dir.empty()) {
                const char* names[ZONES] = {"skin", "forehead", "nose", "cheek", "lips", "chin", "eyelid", "neck", "ear"};
                auto set = std::make_shared<std::vector<Patch>>(ZONES);
                int found = 0;
                for (int z = 0; z < ZONES; ++z) {
                    auto f = (std::filesystem::u8path(dir) / (std::string(names[z]) + ".png")).u8string();
                    int w, h, n;
                    if (auto* d = stbi_load_16(f.c_str(), &w, &h, &n, 1)) {
                        if (w > 1 && h > 1) { (*set)[z] = makePatch(d, w, h); ++found; }
                        stbi_image_free(d);
                    }
                }
                skin.patches = found ? Patches(set) : Patches();
                status = "Завантажено патернів: " + std::to_string(found);
            }
        }
        if (skin.patches) ImGui::SliderFloat("Шматок, мм", &skin.tileMm, 5, 60, "%.0f");
        if (ImGui::Button("Розмітити голову (7 точок)", {-1, 0})) {
            faceMode = true; clicks = 0; faceRev = rev; redraw = true; showHair = false;
        }
        ImGui::SeparatorText("Волоски");
        ImGui::PushItemWidth(150);
        ImGui::Checkbox("Видавлювати волоски", &hair.on);
        ImGui::Checkbox("Світлі / сиві", &hair.light);
        ImGui::SliderInt("Товщина, px", &hair.width, 1, 8);
        ImGui::SliderFloat("Поріг", &hair.sens, 4, 60, "%.0f");
        ImGui::SliderFloat("Мін. довжина", &hair.minLen, 4, 80, "%.0f");
        ImGui::SliderFloat("Висота", &hair.height, 0, 3);
        ImGui::PopItemWidth();
        if (ImGui::Button("Показати волоски на моделі", {-1, 0})) {
            if (faceRev != rev) { clicks = 0; faceRev = rev; }
            tinted = source;
            Image mask = hairMask(source, hair);
            for (size_t i = 0; i < mask.px.size(); i += 3)
                if (mask.px[i]) { tinted.px[i] = 255; tinted.px[i + 1] = 20; tinted.px[i + 2] = 20; }
            faceMode = true; showHair = true; redraw = true;
        }
        if (showHair && ImGui::Button("Сховати волоски", {-1, 0})) { showHair = false; redraw = true; }
        ImGui::Checkbox("Flip V у файлі", &flipV);
        ImGui::BeginDisabled(clicks < 7 || faceRev != rev);
        if (ImGui::Button("Експорт displacement", {-1, 44})) {
            auto out = pfd::save_file("Displacement для ZBrush", "displacement16.tif", {"TIFF 16 біт", "*.tif"}).result();
            if (!out.empty()) { status = "Генерація, це довго..."; exportSkin(p, skin, face, hair, flipV, out); }
        }
        ImGui::EndDisabled();
        if (ImGui::Button("АВТО: готовий результат", {-1, 52})) {
            if (faceRev != rev) { clicks = 0; faceRev = rev; cam = Cam{}; }
            bool manual = clicks == 7;                       // ручна розмітка має пріоритет
            if (manual || autoPoints(mesh, cam, pts)) {
                face.build(pts);
                float col[3] = {}, c2[3];
                for (auto& t : mesh.pos3) for (int k = 0; k < 3; ++k) {   // еталон кольору щоки
                    V3 q = face.local(t[k]);
                    if (std::fabs(std::fabs(q[0]) - 45) < 12 && std::fabs(q[1]) < 15 && q[2] > -60) {
                        sample(source, mesh.tris[&t - mesh.pos3.data()][k], 1, c2);
                        for (int j = 0; j < 3; ++j) col[j] = c2[j];
                    }
                }
                if (col[0] > 0) face.skinRed = redness(col);
                clicks = 7; faceMode = true; showHair = false; redraw = true;
                auto out = pfd::save_file("Зберегти displacement", "displacement16.tif", {"TIFF 16 біт", "*.tif"}).result();
                if (!out.empty()) {
                    Skin sk = skin;
                    status = "Генерація, це довго..."; exportSkin(p, sk, face, hair, flipV, out);
                }
            } else status = "Не вдалося знайти обличчя: поверніть модель лицем до себе";
        }
        ImGui::EndDisabled();
        if (faceMode && ImGui::Button("Повернутися до high-pass", {-1, 0})) faceMode = false;
        if (busy) ImGui::ProgressBar(progress, {-1, 0});
        ImGui::TextWrapped("%s", status.c_str());
        ImGui::End();

        // Перераховуємо прев'ю, коли повзунок відпущено
        if (dirty && loaded && !busy && !ImGui::IsAnyItemActive()) { dirty = false; start(p, prevSize, ""); }

        ImGui::SetNextWindowPos({340, 0});
        ImGui::SetNextWindowSize({ds.x - 340, ds.y});
        ImGui::Begin("view", nullptr, fixed | ImGuiWindowFlags_NoScrollWithMouse);
        if (faceMode && faceRev == rev) {
            const char* ask[] = {"1/7: зовнішній кутик ока ЗЛІВА на екрані", "2/7: зовнішній кутик ока СПРАВА",
                                 "3/7: кінчик носа", "4/7: середина між губами", "5/7: низ підборіддя",
                                 "6/7: поверніть модель вбік і клікніть у центр вуха",
                                 "7/7: центр другого вуха", "Зони визначено. Перевірте кольори з різних боків."};
            ImGui::TextUnformatted(ask[clicks]);
            ImGui::TextDisabled("Перетягування: обертати, колесо: масштаб, права кнопка: зсув, клік: точка");
            const char* names[] = {"Спереду", "Ззаду", "Зліва", "Справа"};
            const float yaws[] = {0, 3.14159f, 1.5708f, -1.5708f};
            for (int i = 0; i < 4; ++i) {
                if (ImGui::Button(names[i])) { cam = Cam{}; cam.yaw = yaws[i]; redraw = true; }
                ImGui::SameLine();
            }
            if (ImGui::Button("Перевернути")) { cam.pitch += 3.14159f; redraw = true; }
            ImGui::SameLine();
            ImGui::BeginDisabled(clicks == 0);
            if (ImGui::Button("Крок назад")) { --clicks; redraw = true; }
            ImGui::EndDisabled();

            if (redraw) {
                redraw = false;
                view = renderView(mesh, showHair ? tinted : source, cam, clicks == 7 && !showHair ? &face : nullptr);
                upload(tex[2], view.img);
            }
            float side = std::max(100.f, std::min(ds.x - 370, ds.y - 130));
            ImVec2 o = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("model", {side, side},
                                   ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
            bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddImage((ImTextureID)(intptr_t)tex[2], o, {o.x + side, o.y + side});
            const float px = view.img.w / side;             // екран -> пікселі вигляду
            ImVec2 d = io.MouseDelta;
            if (active && (d.x != 0 || d.y != 0)) {
                if (ImGui::IsMouseDragging(0)) { cam.yaw += d.x * .01f; cam.pitch += d.y * .01f; redraw = true; }
                if (ImGui::IsMouseDragging(1)) { cam.panX += d.x * px; cam.panY += d.y * px; redraw = true; }
            }
            if (hovered && io.MouseWheel != 0) {
                cam.zoom = std::clamp(cam.zoom * std::pow(1.15f, io.MouseWheel), .3f, 12.f);
                redraw = true;
            }
            ImVec2 moved = ImGui::GetMouseDragDelta(0, 0.f);
            bool click = hovered && ImGui::IsMouseReleased(0) && std::fabs(moved.x) + std::fabs(moved.y) < 6;
            if (click && clicks < 7) {
                int x = std::clamp(int((io.MousePos.x - o.x) * px), 0, view.img.w - 1);
                int y = std::clamp(int((io.MousePos.y - o.y) * px), 0, view.img.h - 1);
                size_t g = (size_t)y * view.img.w + x;
                if (view.hit[g]) {
                    pts[clicks] = view.pos[g];
                    if (clicks == 2) {                      // еталон кольору шкіри: щока
                        size_t c = g >= 90 ? g - 90 : g;
                        face.skinRed = view.red[view.hit[c] ? c : g];
                    }
                    if (++clicks == 7) face.build(pts);
                    redraw = true;
                }
            }
            for (int i = 0; i < clicks; ++i) {              // поставлені точки
                V2 q = view.project(pts[i]);
                ImVec2 c{o.x + q.x / px, o.y + q.y / px};
                if (c.x < o.x || c.y < o.y || c.x > o.x + side || c.y > o.y + side) continue;
                dl->AddCircleFilled(c, 5, IM_COL32(255, 176, 46, 255));
                dl->AddText({c.x + 8, c.y - 10}, IM_COL32_WHITE, std::to_string(i + 1).c_str());
            }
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
            ImGui::TextDisabled("Тут з'явиться прев'ю. Колесо: масштаб, перетягування: переміщення.");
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
