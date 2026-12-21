#include <cstdint>
#include <climits>
#include <iostream>
#include <algorithm>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <imgui.h>
#include <backends/imgui_impl_glfw.h>

#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <backends/imgui_impl_vulkan.h>

#include "graphics_internal.hpp"
#include "application.hpp"

namespace {

    constexpr int32_t default_window_width = 1280;
    constexpr int32_t default_window_height = 720;

    constexpr char default_window_title[] = "Lab 2 - Camera and Lighting";

    GLFWwindow* glfw_window = nullptr;

    double lastFrameTime = 0.0;
    double lastMouseX = 0.0;
    double lastMouseY = 0.0;

    bool firstMouseEvent = true;
    bool cameraMouseControl = false;

} // namespace

int main() {
    int status = EXIT_SUCCESS;

    if (!glfwInit()) {
        std::cerr << "Failed to initialize GLFW\n";
        return EXIT_FAILURE;
    }

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);

    glfw_window = glfwCreateWindow(
        default_window_width,
        default_window_height,
        default_window_title,
        nullptr,
        nullptr
    );

    uint32_t extensionCount = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, nullptr);
    std::cout << extensionCount << " extensions supported\n";

    if (glfw_window == nullptr) {
        status = EXIT_FAILURE;
        goto err_null_window;
    }

    glfwSetFramebufferSizeCallback(
        glfw_window,
        [](GLFWwindow*, int width, int height) {
            if (width == 0 || height == 0) {
                return;
            }
            graphics::internal::resize(width, height);
        }
    );

    if (ImGui::CreateContext() == nullptr) {
        std::cerr << "Failed to create ImGUI context\n";
        status = EXIT_FAILURE;
        goto err_imgui_init;
    }

    if (!ImGui_ImplGlfw_InitForVulkan(glfw_window, true)) {
        std::cerr << "Failed to initialize ImGUI GLFW backend\n";
        status = EXIT_FAILURE;
        goto err_imgui_glfw_init;
    }

    if (!graphics::internal::initialize(glfw_window)) {
        std::cerr << "Failed to initialize graphics\n";
        status = EXIT_FAILURE;
        goto err_graphics_init;
    }

    if (!application::initialize()) {
        std::cerr << "Failed to initialize application\n";
        status = EXIT_FAILURE;
        goto err_application_init;
    }

    lastFrameTime = glfwGetTime();

    while (!glfwWindowShouldClose(glfw_window)) {
        int width = 0;
        int height = 0;
        glfwGetFramebufferSize(glfw_window, &width, &height);

        while (width == 0 || height == 0) {
            glfwGetFramebufferSize(glfw_window, &width, &height);
            glfwWaitEvents();
        }

        glfwPollEvents();

        const double currentTime = glfwGetTime();
        const double time = currentTime;

        float deltaTime =
            static_cast<float>(currentTime - lastFrameTime);
        lastFrameTime = currentTime;

        // Ограничиваем скачок времени после приостановки.
        deltaTime = std::min(deltaTime, 0.1f);

        // Правая кнопка мыши — управление камерой.
        // Опрашиваем состояние вручную, чтобы не перезаписывать
        // callback'и ImGui.
        const bool rightMouseDown =
            glfwGetMouseButton(
                glfw_window,
                GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;

        if (rightMouseDown && !cameraMouseControl) {
            cameraMouseControl = true;
            firstMouseEvent = true;
        }
        else if (!rightMouseDown && cameraMouseControl) {
            cameraMouseControl = false;
        }

        if (cameraMouseControl &&
            !ImGui::GetIO().WantCaptureMouse) {
            double mouseX = 0.0;
            double mouseY = 0.0;
            glfwGetCursorPos(glfw_window, &mouseX, &mouseY);

            if (firstMouseEvent) {
                lastMouseX = mouseX;
                lastMouseY = mouseY;
                firstMouseEvent = false;
            }
            else {
                const float dx =
                    static_cast<float>(mouseX - lastMouseX);
                const float dy =
                    static_cast<float>(lastMouseY - mouseY);

                lastMouseX = mouseX;
                lastMouseY = mouseY;

                if (dx != 0.0f || dy != 0.0f) {
                    application::rotateCamera(dx, dy);
                }
            }
        }
        else {
            firstMouseEvent = true;
        }

        if (!ImGui::GetIO().WantCaptureKeyboard) {
            application::processInput(
                deltaTime,
                glfwGetKey(glfw_window, GLFW_KEY_W) == GLFW_PRESS,
                glfwGetKey(glfw_window, GLFW_KEY_S) == GLFW_PRESS,
                glfwGetKey(glfw_window, GLFW_KEY_A) == GLFW_PRESS,
                glfwGetKey(glfw_window, GLFW_KEY_D) == GLFW_PRESS,
                glfwGetKey(glfw_window, GLFW_KEY_SPACE) == GLFW_PRESS,
                glfwGetKey(
                    glfw_window,
                    GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS,
                glfwGetKey(
                    glfw_window,
                    GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                glfwGetKey(
                    glfw_window,
                    GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS
            );
        }

        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplGlfw_NewFrame();

        ImGui::NewFrame();
        application::update(time);
        ImGui::Render();

        graphics::internal::FrameData fd =
            graphics::internal::prepare();

        application::render(fd);
        graphics::internal::submitAndPresent();
    }

    application::shutdown();
err_application_init:
    graphics::internal::shutdown();
err_graphics_init:
    ImGui_ImplGlfw_Shutdown();
err_imgui_glfw_init:
    ImGui::DestroyContext();
err_imgui_init:
    glfwDestroyWindow(glfw_window);
err_null_window:
    glfwTerminate();

    return status;
}