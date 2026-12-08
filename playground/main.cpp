// FlowFX playground: pick a preset, tweak the atmosphere and the look, and
// watch the smoke evolve. The smoke is drawn with the CPU preview renderer
// and shown in the window as a texture, so there is no GPU smoke code here.
//
// Drag in the viewport to orbit the camera, scroll to zoom.

#include "FlowFX/FlowFXPresets.h"
#include "FlowFX/FlowFXPreview.h"
#include "FlowFX/FlowFXRenderView.h"
#include "FlowFX/FlowFXSystem.h"

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

using namespace FlowFX;

namespace {
	// Where each preset's emitter sits and where the camera looks.
	struct EffectSetup {
		Presets::Effect effect;
		glm::vec3 emitterPosition;
		glm::vec3 emitterDirection;
		float cameraDistance;
		float cameraHeight;
	};

	const EffectSetup kEffects[] = {
		{Presets::Effect::ExhaustOilSmoke, {0.0f, 0.35f, 0.0f}, {0.0f, 0.25f, 1.0f}, 6.0f, 1.0f},
		{Presets::Effect::DieselStack, {0.0f, 1.2f, 0.0f}, {0.0f, 1.0f, 0.0f}, 12.0f, 4.0f},
		{Presets::Effect::ColdStartVapour, {0.0f, 0.35f, 0.0f}, {0.0f, 0.2f, 1.0f}, 6.0f, 1.0f},
		{Presets::Effect::CoolantVent, {0.0f, 0.7f, 0.0f}, {0.0f, 1.0f, 0.2f}, 8.0f, 2.2f},
		{Presets::Effect::ThickCoolantFog, {0.0f, 1.1f, 0.0f}, {0.0f, -0.25f, 1.0f}, 9.0f, 1.2f},
		{Presets::Effect::HeavyFloorFog, {0.0f, 0.9f, 0.0f}, {0.0f, -0.3f, 1.0f}, 10.0f, 1.0f},
		{Presets::Effect::TyreSmoke, {0.0f, 0.05f, 0.0f}, {0.0f, 0.45f, -1.0f}, 6.0f, 1.0f},
		{Presets::Effect::WheelDust, {0.0f, 0.1f, 0.0f}, {0.0f, 0.5f, -1.0f}, 7.0f, 1.0f},
		{Presets::Effect::BrakeSmoke, {0.0f, 0.3f, 0.0f}, {0.0f, 0.6f, -0.4f}, 5.0f, 0.8f},
	};
	constexpr int kEffectCount = static_cast<int>(sizeof(kEffects) / sizeof(kEffects[0]));

	struct Resolution {
		const char* label;
		uint32_t width;
		uint32_t height;
	};

	const Resolution kResolutions[] = {
		{"480 x 270", 480u, 270u},
		{"640 x 360", 640u, 360u},
		{"960 x 540", 960u, 540u},
		{"1280 x 720", 1280u, 720u},
	};

	// Everything the UI can change.
	struct Settings {
		int effect = 4;   // thick coolant fog
		bool paused = false;
		float timeScale = 1.0f;
		bool emitting = true;
		float parcelRateScale = 1.0f;

		float windSpeed = 0.0f;       // m/s at 10 m
		float windAngle = 0.0f;       // degrees
		float humidity = 0.75f;       // 0..1
		float airCelsius = 15.0f;
		float groundOffset = 8.0f;    // K above air

		float yaw = -27.0f;           // degrees
		float pitch = 8.0f;           // degrees
		float distance = 9.0f;        // m
		float targetHeight = 1.2f;    // m

		bool backlit = false;
		float exposure = 0.45f;
		bool billowNoise = true;
		float erosion = 0.45f;
		float detail = 0.85f;
		float featureSize = 0.55f;
		int octaves = 3;
		int resolution = 1;
	};

	class Playground {
	public:
		Playground() {
			LoadPreset();
		}

		// Starts a fresh simulation of the selected preset and resets every
		// slider to that preset's defaults.
		void LoadPreset() {
			const EffectSetup& setup = kEffects[m_Settings.effect];
			ResetSimulation();

			const Atmosphere& atmosphere = m_System->GetAtmosphere();
			m_Settings.windSpeed = atmosphere.windSpeedAtReference;
			m_Settings.humidity = atmosphere.relativeHumidity;
			m_Settings.airCelsius = KelvinToCelsius(atmosphere.seaLevelTemperature);
			m_Settings.groundOffset = atmosphere.groundTemperatureOffset;
			m_Settings.parcelRateScale = 1.0f;
			m_Settings.emitting = true;
			m_Settings.distance = setup.cameraDistance;
			m_Settings.targetHeight = setup.cameraHeight;
		}

		// Starts a fresh simulation but keeps the current slider values.
		void ResetSimulation() {
			const EffectSetup& setup = kEffects[m_Settings.effect];
			m_System = std::make_unique<System>();
			m_Emitter = Presets::InstallStandalone(*m_System, setup.effect,
				setup.emitterPosition, setup.emitterDirection);
			m_DefaultParcelRate = m_System->GetEmitter(m_Emitter).parcelsPerSecond;
			m_View = std::make_unique<RenderView>();
			m_SimulatedTime = 0.0f;
			m_StepAccumulator = 0.0f;
		}

		void Update(const float frameSeconds) {
			ApplySettings();
			if (m_Settings.paused) {
				return;
			}

			// Fixed 60 Hz steps. Frame time is clamped so a slow frame can't snowball.
			const float step = 1.0f / 60.0f;
			m_StepAccumulator += std::min(frameSeconds, 0.1f) * m_Settings.timeScale;
			while (m_StepAccumulator >= step) {
				m_System->Update(step);
				m_StepAccumulator -= step;
				m_SimulatedTime += step;
			}
		}

		// Renders the smoke on the CPU and uploads it to an OpenGL texture.
		void Render(const float frameSeconds) {
			const auto start = std::chrono::steady_clock::now();
			const Resolution& resolution = kResolutions[m_Settings.resolution];

			PreviewCamera camera{};
			camera.width = resolution.width;
			camera.height = resolution.height;
			camera.fovYDegrees = 42.0f;
			camera.target = glm::vec3(0.0f, m_Settings.targetHeight, 0.0f);
			const float yaw = glm::radians(m_Settings.yaw);
			const float pitch = glm::radians(m_Settings.pitch);
			camera.position = camera.target + m_Settings.distance
				* glm::vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), -std::cos(pitch) * std::cos(yaw));
			camera.position.y = std::max(camera.position.y, 0.1f);

			RenderLight sun{};
			const glm::vec3 viewDirection = glm::normalize(camera.target - camera.position);
			sun.direction = m_Settings.backlit
				? glm::normalize(viewDirection + glm::vec3(0.0f, -0.45f, 0.0f))
				: glm::normalize(glm::vec3(-0.78f, -0.42f, 0.30f));
			sun.color = glm::vec3(1.0f, 0.95f, 0.87f);
			sun.intensity = 3.0f;
			sun.castsVolumetricShadow = true;
			const std::vector<RenderLight> lights = {sun};

			m_View->settings.crowdingOcclusionStrength = 0.0f;
			m_View->settings.ambientColor = glm::vec3(0.090f, 0.110f, 0.150f);
			m_View->Build(*m_System, camera.ToRenderCamera(), lights, std::max(frameSeconds, 1.0f / 60.0f));

			PreviewSettings preview{};
			preview.checkerSize = 2.0f;
			preview.groundAlbedo = glm::vec3(0.17f, 0.168f, 0.165f);
			preview.groundAlbedoAlt = glm::vec3(0.205f, 0.202f, 0.198f);
			preview.billowDensityDetail = m_Settings.billowNoise;
			preview.silhouetteErosion = m_Settings.erosion;
			preview.densityDetailStrength = m_Settings.detail;
			preview.densityFeatureSize = m_Settings.featureSize;
			preview.densityDetailOctaves = m_Settings.octaves;
			preview.densityDetailTime = m_SimulatedTime;

			const PreviewImage image = RenderPreview(*m_View, camera, lights, preview, &m_System->MixingFieldRef());
			const std::vector<uint8_t> pixels = EncodeSRGB(image, m_Settings.exposure);
			UploadTexture(image.width, image.height, pixels);

			const auto end = std::chrono::steady_clock::now();
			m_RenderMilliseconds = std::chrono::duration<float, std::milli>(end - start).count();
		}

		void DrawControls() {
			ImGui::Text("%.0f fps", ImGui::GetIO().Framerate);
			ImGui::SeparatorText("Effect");
			if (ImGui::BeginCombo("Preset", Presets::EffectName(kEffects[m_Settings.effect].effect))) {
				for (int i = 0; i < kEffectCount; ++i) {
					if (ImGui::Selectable(Presets::EffectName(kEffects[i].effect), i == m_Settings.effect)) {
						m_Settings.effect = i;
						LoadPreset();
					}
				}
				ImGui::EndCombo();
			}
			if (ImGui::Button(m_Settings.paused ? "Play" : "Pause")) {
				m_Settings.paused = !m_Settings.paused;
			}
			ImGui::SameLine();
			if (ImGui::Button("Restart")) {
				ResetSimulation();
			}
			ImGui::SameLine();
			if (ImGui::Button("Preset defaults")) {
				LoadPreset();
			}
			ImGui::SliderFloat("Time scale", &m_Settings.timeScale, 0.1f, 4.0f);
			ImGui::Checkbox("Emitting", &m_Settings.emitting);
			ImGui::SliderFloat("Parcel rate", &m_Settings.parcelRateScale, 0.25f, 4.0f, "x%.2f");
			ImGui::SetItemTooltip("Quality only: more, smaller parcels carrying the same total mass.");

			ImGui::SeparatorText("Atmosphere");
			ImGui::SliderFloat("Wind", &m_Settings.windSpeed, 0.0f, 15.0f, "%.1f m/s");
			ImGui::SliderFloat("Wind direction", &m_Settings.windAngle, -180.0f, 180.0f, "%.0f deg");
			ImGui::SliderFloat("Humidity", &m_Settings.humidity, 0.0f, 1.0f, "%.2f");
			ImGui::SliderFloat("Air temperature", &m_Settings.airCelsius, -20.0f, 40.0f, "%.1f C");
			ImGui::SliderFloat("Ground warmth", &m_Settings.groundOffset, 0.0f, 20.0f, "+%.1f K");

			ImGui::SeparatorText("Look");
			ImGui::Combo("Resolution", &m_Settings.resolution, [](void*, int index) {
				return kResolutions[index].label;
			}, nullptr, static_cast<int>(sizeof(kResolutions) / sizeof(kResolutions[0])));
			ImGui::Checkbox("Backlit", &m_Settings.backlit);
			ImGui::SliderFloat("Exposure", &m_Settings.exposure, 0.1f, 2.0f);
			ImGui::Checkbox("Billow noise", &m_Settings.billowNoise);
			ImGui::SliderFloat("Edge erosion", &m_Settings.erosion, 0.0f, 1.0f);
			ImGui::SliderFloat("Density detail", &m_Settings.detail, 0.0f, 1.5f);
			ImGui::SliderFloat("Feature size", &m_Settings.featureSize, 0.1f, 2.0f);
			ImGui::SliderInt("Octaves", &m_Settings.octaves, 1, 6);

			ImGui::SeparatorText("Camera");
			ImGui::SliderFloat("Yaw", &m_Settings.yaw, -180.0f, 180.0f, "%.0f deg");
			ImGui::SliderFloat("Pitch", &m_Settings.pitch, -5.0f, 80.0f, "%.0f deg");
			ImGui::SliderFloat("Distance", &m_Settings.distance, 1.0f, 40.0f, "%.1f m");
			ImGui::SliderFloat("Target height", &m_Settings.targetHeight, 0.0f, 10.0f, "%.1f m");

			ImGui::SeparatorText("Stats");
			const SystemDiagnostics& diagnostics = m_System->Diagnostics();
			ImGui::Text("Time        %.1f s", m_SimulatedTime);
			ImGui::Text("Parcels     %zu", diagnostics.parcelCount);
			ImGui::Text("Billboards  %zu", m_View->Stats().visibleCount);
			ImGui::Text("Simulation  %.2f ms", diagnostics.simulationMilliseconds);
			ImGui::Text("Render      %.2f ms", m_RenderMilliseconds);
		}

		// Shows the smoke image scaled to fit, and orbits/zooms the camera
		// with the mouse.
		void DrawViewport() {
			const ImVec2 available = ImGui::GetContentRegionAvail();
			const Resolution& resolution = kResolutions[m_Settings.resolution];
			const float aspect = static_cast<float>(resolution.width) / static_cast<float>(resolution.height);
			ImVec2 size(available.x, available.x / aspect);
			if (size.y > available.y) {
				size = ImVec2(available.y * aspect, available.y);
			}
			ImGui::Image(static_cast<ImTextureID>(m_Texture), size);

			if (ImGui::IsItemHovered()) {
				const ImGuiIO& io = ImGui::GetIO();
				if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
					m_Settings.yaw += io.MouseDelta.x * 0.3f;
					m_Settings.pitch = std::clamp(m_Settings.pitch + io.MouseDelta.y * 0.3f, -5.0f, 80.0f);
				}
				if (io.MouseWheel != 0.0f) {
					m_Settings.distance = std::clamp(m_Settings.distance * std::pow(0.9f, io.MouseWheel), 1.0f, 40.0f);
				}
			}
		}

		void DestroyTexture() {
			if (m_Texture != 0u) {
				glDeleteTextures(1, &m_Texture);
				m_Texture = 0u;
			}
		}

	private:
		// Pushes the slider values into the simulation.
		void ApplySettings() {
			Atmosphere& atmosphere = m_System->GetAtmosphere();
			const float angle = glm::radians(m_Settings.windAngle);
			atmosphere.windDirection = glm::vec3(std::cos(angle), 0.0f, std::sin(angle));
			atmosphere.windSpeedAtReference = m_Settings.windSpeed;
			atmosphere.relativeHumidity = m_Settings.humidity;
			atmosphere.seaLevelTemperature = CelsiusToKelvin(m_Settings.airCelsius);
			atmosphere.groundTemperatureOffset = m_Settings.groundOffset;

			EmitterDesc& emitter = m_System->GetEmitter(m_Emitter);
			emitter.enabled = m_Settings.emitting;
			emitter.parcelsPerSecond = m_DefaultParcelRate * m_Settings.parcelRateScale;
		}

		void UploadTexture(const uint32_t width, const uint32_t height, const std::vector<uint8_t>& rgb) {
			if (m_Texture == 0u) {
				glGenTextures(1, &m_Texture);
				glBindTexture(GL_TEXTURE_2D, m_Texture);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			}
			glBindTexture(GL_TEXTURE_2D, m_Texture);
			glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, static_cast<GLsizei>(width), static_cast<GLsizei>(height),
				0, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
		}

		Settings m_Settings{};
		std::unique_ptr<System> m_System;
		std::unique_ptr<RenderView> m_View;
		EmitterHandle m_Emitter{};
		float m_DefaultParcelRate = 0.0f;
		float m_SimulatedTime = 0.0f;
		float m_StepAccumulator = 0.0f;
		float m_RenderMilliseconds = 0.0f;
		GLuint m_Texture = 0u;
	};
}

int main() {
	if (!glfwInit()) {
		std::fprintf(stderr, "Failed to initialise GLFW\n");
		return 1;
	}

	// OpenGL 3.2 core works everywhere, including macOS.
	glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
	glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
	glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);

	GLFWwindow* window = glfwCreateWindow(1600, 900, "FlowFX Playground", nullptr, nullptr);
	if (!window) {
		std::fprintf(stderr, "Failed to create a window\n");
		glfwTerminate();
		return 1;
	}
	glfwMakeContextCurrent(window);
	glfwSwapInterval(1);

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGui::GetIO().IniFilename = nullptr;
	ImGui::StyleColorsDark();
	ImGui_ImplGlfw_InitForOpenGL(window, true);
	ImGui_ImplOpenGL3_Init("#version 150");

	Playground playground;
	double lastTime = glfwGetTime();

	while (!glfwWindowShouldClose(window)) {
		glfwPollEvents();

		const double now = glfwGetTime();
		const float frameSeconds = static_cast<float>(now - lastTime);
		lastTime = now;

		playground.Update(frameSeconds);
		playground.Render(frameSeconds);

		ImGui_ImplOpenGL3_NewFrame();
		ImGui_ImplGlfw_NewFrame();
		ImGui::NewFrame();

		// Controls on the left, viewport filling the rest.
		const ImVec2 display = ImGui::GetIO().DisplaySize;
		const float panelWidth = 360.0f;
		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse;

		ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
		ImGui::SetNextWindowSize(ImVec2(panelWidth, display.y));
		ImGui::Begin("FlowFX", nullptr, flags);
		playground.DrawControls();
		ImGui::End();

		ImGui::SetNextWindowPos(ImVec2(panelWidth, 0.0f));
		ImGui::SetNextWindowSize(ImVec2(display.x - panelWidth, display.y));
		ImGui::Begin("Viewport", nullptr, flags | ImGuiWindowFlags_NoTitleBar);
		playground.DrawViewport();
		ImGui::End();

		ImGui::Render();
		int width = 0;
		int height = 0;
		glfwGetFramebufferSize(window, &width, &height);
		glViewport(0, 0, width, height);
		glClearColor(0.08f, 0.08f, 0.09f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
		glfwSwapBuffers(window);
	}

	playground.DestroyTexture();
	ImGui_ImplOpenGL3_Shutdown();
	ImGui_ImplGlfw_Shutdown();
	ImGui::DestroyContext();
	glfwDestroyWindow(window);
	glfwTerminate();
	return 0;
}
