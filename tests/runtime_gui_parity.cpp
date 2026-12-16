/*
 * Copyright (C) 2026 AuroraShade contributors
 * SPDX-License-Identifier: BSD-3-Clause
 */

// Run against both GUI and headless DLLs. Uses a hidden window and D3D11 WARP;
// keyboard messages are posted only to the test window, never to the desktop.
#include <Windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include "reshade_api.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using Microsoft::WRL::ComPtr;
using reshade::api::effect_runtime;
namespace fs = std::filesystem;

static void require(bool condition, const char *message)
{
	if (!condition)
		throw std::runtime_error(message);
}

static void write_file(const fs::path &path, const std::string &text)
{
	std::ofstream stream(path, std::ios::binary);
	stream << text;
	require(stream.good(), "Could not write test fixture");
}

static std::string read_file(const fs::path &path)
{
	std::ifstream stream(path, std::ios::binary);
	return { std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };
}

static std::string shader(bool extra)
{
	return std::string(
		"#ifndef BIND_MODE\n#define BIND_MODE 0\n#endif\n"
		"#ifndef EXTRA\n#define EXTRA 0\n#endif\n"
		"uniform float Gain = 0.25;\n"
		"uniform bool Flag = false;\n"
		"uniform int Mode < ui_bind = \"BIND_MODE\"; > = BIND_MODE;\n") +
		(extra ? "uniform int Extra < ui_bind = \"EXTRA\"; > = EXTRA;\n" : "") +
		"void VS(uint id : SV_VertexID, out float4 pos : SV_Position) {\n"
		"pos = float4(id == 2 ? 3.0 : -1.0, id == 1 ? 3.0 : -1.0, 0.0, 1.0); }\n"
		"float4 PS() : SV_Target { return float4(Gain, Flag ? 1.0 : 0.0, Mode * 0.1, 1.0); }\n"
		"technique Main { pass { VertexShader = VS; PixelShader = PS; } }\n";
}

int main(int argc, char **argv)
{
	try
	{
		require(argc == 3, "Usage: runtime_gui_parity <DLL> <new-output-directory>");
		const fs::path dll_path = fs::absolute(argv[1]);
		const fs::path root = fs::absolute(argv[2]);
		require(!fs::exists(root), "Use a new output directory to preserve existing fixtures");
		fs::create_directories(root);
		SetEnvironmentVariableW(L"RESHADE_DISABLE_GRAPHICS_HOOK", L"1");
		SetEnvironmentVariableW(L"RESHADE_DISABLE_LOADING_CHECK", L"1");
		const HMODULE module = LoadLibraryW(dll_path.c_str());
		require(module != nullptr, "Could not load ReShade DLL");
		const auto create = reinterpret_cast<bool (*)(reshade::api::device_api, void *, void *, void *, const char *, effect_runtime **)>(GetProcAddress(module, "ReShadeCreateEffectRuntime"));
		const auto destroy = reinterpret_cast<void (*)(effect_runtime *)>(GetProcAddress(module, "ReShadeDestroyEffectRuntime"));
		const auto present = reinterpret_cast<void (*)(effect_runtime *)>(GetProcAddress(module, "ReShadeUpdateAndPresentEffectRuntime"));
		require(create && destroy && present, "Missing effect runtime exports");

		const HWND window = CreateWindowW(L"STATIC", L"AuroraShade runtime regression", WS_OVERLAPPEDWINDOW, 0, 0, 320, 240, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
		require(window != nullptr, "Could not create hidden test window");
		DXGI_SWAP_CHAIN_DESC desc = {};
		desc.BufferDesc.Width = 320;
		desc.BufferDesc.Height = 240;
		desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = 1;
		desc.OutputWindow = window;
		desc.Windowed = TRUE;
		ComPtr<ID3D11Device> device;
		ComPtr<ID3D11DeviceContext> context;
		ComPtr<IDXGISwapChain> swapchain;
		require(SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &desc, &swapchain, &device, nullptr, &context)), "Could not create WARP device");

		const struct
		{
			int feature;
			bool auto_save;
			bool ui_bind;
		} scenarios[] = {
			{ 1, false, true },
			{ 1, true,  true },
			{ 3, true,  true },
			{ 4, true,  true },
			{ 1, false, false },
			{ 1, true,  false },
		};
		for (size_t scenario = 0; scenario != std::size(scenarios); ++scenario)
		{
			const auto [feature, auto_save, ui_bind] = scenarios[scenario];
			const fs::path directory = root / std::to_string(scenario);
			fs::create_directory(directory);
			const fs::path preset = directory / "preset.ini";
			const fs::path config = directory / "ReShade.ini";
			write_file(directory / "Parity.fx", shader(true));
			write_file(preset,
				std::string("Techniques=Main@Parity.fx") + (feature == 3 ? ",Main@Parity.fx+copy" : "") +
				"\nTechniqueGroup1=Main@Parity.fx\nKeyMain@Parity.fx=119,0,0,0\n" +
				(feature == 4 ? "Flairs=Night\nCurrentFlair=Night\n" : "") +
				"[Parity.fx]\nGain=0.25\nFlag=0\nKeyFlag=118,0,0,0\nMode=1\nExtra=2\nPreprocessorDefinitions=BIND_MODE=1,EXTRA=2\n" +
				(feature == 3 ? "[Parity.fx+copy]\nGain=0.6\n" : "") +
				(feature == 4 ? "[Parity.fx|Night]\nGain=0.5\nFlag=0\n" : ""));
			const std::string original_preset = read_file(preset);
			write_file(config,
				"[GENERAL]\nAuroraAutoFeature=" + std::to_string(feature == 1) + "\nEffectSearchPaths=" + directory.u8string() + "\nPresetPath=" + preset.u8string() +
				"\nIntermediateCachePath=" + directory.u8string() + "\nNoEffectCache=1\nEffectTimeDelay=250\nAuroraFeature=" + std::to_string(feature) +
				"\nUIBindSupport=" + (ui_bind ? "1" : "0") +
				"\n[OVERLAY]\nTutorialProgress=4\nShowFPS=0\nAutoSavePreset=" + (auto_save ? "1" : "0") +
				"\n[INPUT]\nKeyEffects=117,0,0,0\nKeyNextFlair=120,0,0,0\nKeyReload=121,0,0,0\n" +
				(scenario == 1 ? "" : "[SCREENSHOT]\nPostSaveCommandEnabled=0\n"));

			effect_runtime *runtime = nullptr;
			require(create(reshade::api::device_api::d3d11, device.Get(), context.Get(), swapchain.Get(), config.u8string().c_str(), &runtime), "Could not initialize effect runtime");
			const auto tick = [&]() {
				MSG message;
				while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
					DispatchMessageW(&message);
				present(runtime);
				Sleep(10);
			};
			const auto run_for = [&](int milliseconds) {
				const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
				do { tick(); } while (std::chrono::steady_clock::now() < end);
			};
			const auto key = [&](WPARAM code) {
				PostMessageW(window, WM_KEYDOWN, code, 1);
				tick();
				PostMessageW(window, WM_KEYUP, code, (1LL << 31) | (1LL << 30) | 1);
				tick();
			};
			tick();
			require(runtime->find_uniform_variable("Parity.fx", "Gain") == 0, "Initial loading delay was ignored");
			run_for(1500);
			auto gain = runtime->find_uniform_variable("Parity.fx", "Gain");
			require(gain != 0, "Effects did not load after the delay");
			float value = 0;
			runtime->get_uniform_value_float(gain, &value, 1);
			require(value == (feature == 4 ? 0.5f : 0.25f), "Preset/flair uniform value is incorrect");
			int mode = 0;
			runtime->get_uniform_value_int(runtime->find_uniform_variable("Parity.fx", "Mode"), &mode, 1);
			require(mode == 1, "ui_bind preset value did not load");
			if (feature == 1)
			{
				// Internal reloads preserve edits. An explicit reload discards even pending auto-save writes.
				runtime->set_uniform_value_float(gain, 0.625f);
				runtime->save_current_preset();
				if (!auto_save)
				{
					runtime->reload_effect_next_frame(nullptr);
					run_for(1500);
					gain = runtime->find_uniform_variable("Parity.fx", "Gain");
					require(gain != 0, "Internal reload failed");
					runtime->get_uniform_value_float(gain, &value, 1);
					require(value == 0.625f, "Internal reload discarded the cached preset");
				}
				key(VK_F10);
				run_for(1500);
				gain = runtime->find_uniform_variable("Parity.fx", "Gain");
				require(gain != 0, "Manual reload failed");
				runtime->get_uniform_value_float(gain, &value, 1);
				require(value == 0.25f && read_file(preset) == original_preset, "Manual reload did not discard the cached preset");
			}
			key(VK_F6);
			require(!runtime->get_effects_state(), "Effects shortcut did not disable effects");
			key(VK_F6);
			require(runtime->get_effects_state(), "Effects shortcut did not enable effects");
			key(VK_F7);
			bool flag = false;
			runtime->get_uniform_value_bool(runtime->find_uniform_variable("Parity.fx", "Flag"), &flag, 1);
			require(flag, "Uniform shortcut did not change the value");
			const auto technique = runtime->find_technique("Parity.fx", "Main");
			key(VK_F8);
			require(!runtime->get_technique_state(technique), "Technique shortcut did not disable the technique");
			key(VK_F8);
			require(runtime->get_technique_state(technique), "Technique shortcut did not enable the technique");
			run_for(1200);
			require(auto_save ? read_file(preset).find("Flag=1") != std::string::npos : read_file(preset) == original_preset, "Shortcut auto-save policy was not honored");

			if (feature == 4)
			{
				key(VK_F9);
				run_for(100);
				runtime->get_uniform_value_float(gain, &value, 1);
				require(value == 0.25f, "Flair shortcut did not return to the base flair");
			}
			if (feature == 3)
			{
				unsigned int count = 0;
				runtime->enumerate_techniques(nullptr, [](effect_runtime *, reshade::api::effect_technique, void *data) { ++*static_cast<unsigned int *>(data); }, &count);
				require(count == 2, "Preset clone was not restored");
			}

			runtime->set_uniform_value_float(gain, 0.75f);
			runtime->save_current_preset();
			run_for(1200);
			require(auto_save ? read_file(preset).find("Gain=0.750000") != std::string::npos : read_file(preset) == original_preset, "API save policy was not honored");
			write_file(directory / "Parity.fx", shader(false));
			runtime->reload_effect_next_frame("Parity.fx");
			run_for(1500);
			require(runtime->find_uniform_variable("Parity.fx", "Gain") != 0 && runtime->find_uniform_variable("Parity.fx", "Extra") == 0, "Single-effect reload failed");
			if (feature == 3)
			{
				// A base-only reload appends its techniques after the clone's in storage.
				for (const char *scope : { "Parity.fx", "Parity.fx+copy" })
				{
					const auto found = runtime->find_technique(scope, "Main");
					require(found != 0, "Missing technique in the requested instance");
					char name[64] = {};
					runtime->get_technique_effect_name(found, name);
					require(std::string(name) == scope, "Technique lookup returned a sibling instance");

					unsigned int matches = 0;
					runtime->enumerate_techniques(scope, [&](effect_runtime *, reshade::api::effect_technique item) {
						require(item == found, "Filtered enumeration returned a sibling technique");
						++matches;
					});
					require(matches == 1, "Filtered technique count is incorrect");
				}
			}
			const fs::path exported = directory / "exported.ini";
			runtime->export_current_preset(exported.u8string().c_str());
			const std::string saved_preset = read_file(exported);
			const auto section_contains = [&](const std::string &section, const std::string &text) {
				const size_t start = saved_preset.find(section);
				return start != std::string::npos && saved_preset.find(text, start) < saved_preset.find('[', start + 1);
			};
			if (ui_bind)
				require(!section_contains("[Parity.fx]", "EXTRA="), "The base effect retained an orphan macro");
			require(read_file(exported).find("TechniqueGroup1=Main@Parity.fx") != std::string::npos, "Technique group was lost");
			if (feature == 1)
			{
				// Start in standard mode. Only the sections identify this as a GS3 preset.
				const fs::path sections = directory / "sections.ini";
				write_file(sections, "Techniques=Main@Parity.fx\n[Parity.fx+empty]\n[Parity.fx+stored]\nGain=0.625\n"
					"[Parity.fx+]\n[Parity.fx+bad.id]\n[Parity.fx+bad|Night]\n");
				runtime->set_current_preset_path(sections.u8string().c_str());
				const auto check_sections = [&]() {
					run_for(1000);
					const auto empty = runtime->find_technique("Parity.fx+empty", "Main");
					const auto stored = runtime->find_uniform_variable("Parity.fx+stored", "Gain");
					require(empty != 0 && !runtime->get_technique_state(empty) && stored != 0, "Section-only clone missing or enabled");
					runtime->get_uniform_value_float(stored, &value, 1);
					require(value == 0.625f, "Disabled clone lost its section value");
					unsigned int count = 0;
					runtime->enumerate_techniques(nullptr, [&](effect_runtime *, reshade::api::effect_technique) { ++count; });
					require(count == 3, "Invalid section produced a clone");
				};
				check_sections();
				runtime->reload_effect_next_frame(nullptr);
				check_sections();
				const fs::path snapshot = directory / "sections-export.ini";
				runtime->export_current_preset(snapshot.u8string().c_str());
				const std::string contents = read_file(snapshot);
				require(contents.find("[Parity.fx+empty]") != std::string::npos && contents.find("Gain=0.625") != std::string::npos,
					"Export lost a disabled clone or its settings");

				// A clone can occur in any subset of the three sources, including just one list.
				const fs::path mixed = directory / "mixed.ini";
				write_file(mixed, "Techniques=Main@Parity.fx,Main@Parity.fx+enabled,Main@Parity.fx+both\n"
					"TechniqueSorting=Main@Parity.fx+ordered,Main@Parity.fx+both,Main@Parity.fx+ordered\n"
					"[Parity.fx+both]\n[Parity.fx+only]\n");
				runtime->set_current_preset_path(mixed.u8string().c_str());
				run_for(1000);
				unsigned int count = 0;
				runtime->enumerate_techniques(nullptr, [&](effect_runtime *, reshade::api::effect_technique) { ++count; });
				require(count == 5 && runtime->find_technique("Parity.fx+stored", "Main") == 0, "Clone union or preset isolation failed");
				for (const char *id : { "enabled", "ordered", "both", "only" })
				{
					const auto item = runtime->find_technique((std::string("Parity.fx+") + id).c_str(), "Main");
					require(item != 0 && runtime->get_technique_state(item) == (std::string(id) == "enabled" || std::string(id) == "both"),
						"Clone activation must follow Techniques");
				}
				const fs::path migrated = directory / "mixed-export.ini";
				runtime->export_current_preset(migrated.u8string().c_str());
				const std::string result = read_file(migrated);
				require(result.find("[Parity.fx+ordered]") != std::string::npos && result.find("[Parity.fx+enabled]") != std::string::npos &&
					result.find("Parity.fx+empty") == std::string::npos, "Export failed to migrate the current clone set");

				const fs::path plain = directory / "plain.ini";
				write_file(plain, "Techniques=Main@Parity.fx\n");
				runtime->set_current_preset_path(plain.u8string().c_str());
				run_for(1000);
				count = 0;
				runtime->enumerate_techniques(nullptr, [&](effect_runtime *, reshade::api::effect_technique) { ++count; });
				require(count == 1 && runtime->find_technique("Parity.fx", "Main") != 0, "Clones leaked into a standard preset");

				if (scenario == 1)
				{
					write_file(directory / "Parity.fx", shader(false) +
						"technique Tail { pass { VertexShader = VS; PixelShader = PS; } }\n");
					runtime->reload_effect_next_frame(nullptr);
					run_for(1000);
					const auto tail = runtime->find_technique("Parity.fx", "Tail");
					require(tail != 0 && !runtime->get_technique_state(tail), "Missing disabled sorting suffix");
					const fs::path prefix = directory / "prefix.ini";
					runtime->export_current_preset(prefix.u8string().c_str());
					const std::string text = read_file(prefix);
					require(text.find("Techniques=Main@Parity.fx") != std::string::npos && text.find("TechniqueSorting=") == std::string::npos,
						"A matching prefix should not require an explicit sorting list");
				}
			}
			if (feature == 3)
			{
				// Restore a new clone from an idle runtime and again while finalizing a full reload.
				const fs::path clones = directory / "clones.ini";
				write_file(clones, "Techniques=Main@Parity.fx,Main@Parity.fx+copy,Main@Parity.fx+copy2\n"
					"TechniqueSorting=Main@Parity.fx+copy2,Main@Parity.fx+copy,Main@Parity.fx+copy2,Main@Parity.fx\n"
					"[Parity.fx+copy]\nGain=0.5\n[Parity.fx+copy2]\nGain=0.875\n");
				runtime->set_current_preset_path(clones.u8string().c_str());
				const auto check_clones = [&](const fs::path &snapshot) {
					run_for(1500);
					unsigned int base = 0, copy = 0, copy2 = 0;
					runtime->enumerate_techniques(nullptr, [&](effect_runtime *, reshade::api::effect_technique item) {
						char name[64] = {};
						runtime->get_technique_effect_name(item, name);
						require(runtime->get_technique_state(item), "Restored technique is disabled");
						base += std::string(name) == "Parity.fx";
						copy += std::string(name) == "Parity.fx+copy";
						copy2 += std::string(name) == "Parity.fx+copy2";
					});
					require(base == 1 && copy == 1 && copy2 == 1, "Missing or duplicated GS3 instance");
					runtime->export_current_preset(snapshot.u8string().c_str());
					const std::string contents = read_file(snapshot);
					const auto has_gain = [&](const std::string &section, const std::string &expected) {
						const size_t start = contents.find(section);
						return start != std::string::npos && contents.find(expected, start) < contents.find('[', start + 1);
					};
					require(has_gain("[Parity.fx+copy]", "Gain=0.500000") && has_gain("[Parity.fx+copy2]", "Gain=0.875000"), "Clone values were mixed up");
				};
				check_clones(directory / "clones-export.ini");
				runtime->reload_effect_next_frame(nullptr);
				check_clones(directory / "clones-reloaded.ini");

				// Failed clones have no technique handles. Saving must keep their references
				// so that repairing a macro can restore the intended technique and its group.
				write_file(directory / "Parity.fx", "#if BROKEN_OPTION\n#error Invalid clone option\n#endif\n" + shader(false));
				const fs::path broken = directory / "broken.ini";
				write_file(broken, "Techniques=Main@Parity.fx,Main@Parity.fx+A,Main@Parity.fx+AB\n"
					"TechniqueGroup2=Main@Parity.fx+AB\nKeyMain@Parity.fx+AB=113,0,0,0\n"
					"[Parity.fx+A]\nPreprocessorDefinitions=BROKEN_OPTION=1\n"
					"[Parity.fx+AB]\nPreprocessorDefinitions=BROKEN_OPTION=1\n");
				runtime->set_current_preset_path(broken.u8string().c_str());
				run_for(1200);
				require(runtime->find_technique("Parity.fx", "Main") != 0 && runtime->find_technique("Parity.fx+AB", "Main") == 0, "Invalid clone fixture did not fail independently");
				runtime->save_current_preset();
				runtime->reload_effect_next_frame(nullptr);
				run_for(1200);
				runtime->set_preprocessor_definition_for_effect("Parity.fx+AB", "BROKEN_OPTION", "0");
				run_for(1200);
				const auto repaired = runtime->find_technique("Parity.fx+AB", "Main");
				require(repaired != 0 && runtime->get_technique_state(repaired), "Failed clone was lost on save");
				const fs::path repaired_file = directory / "repaired.ini";
				runtime->export_current_preset(repaired_file.u8string().c_str());
				const std::string repaired_text = read_file(repaired_file);
				require(repaired_text.find("TechniqueGroup2=Main@Parity.fx+AB") != std::string::npos &&
					repaired_text.find("KeyMain@Parity.fx+AB=113") != std::string::npos, "Failed clone lost its group or shortcut");
			}
			destroy(runtime);
			require(read_file(config).find(scenario == 1 ? "PostSaveCommandEnabled=1" : "PostSaveCommandEnabled=0") != std::string::npos, "Screenshot command default/persistence is incorrect");
			std::cout << "PASS feature=" << feature << " auto_save=" << auto_save << " ui_bind=" << ui_bind << '\n';
		}
		DestroyWindow(window);
		// Keep the module loaded until process exit, after all COM wrappers are released.
		return 0;
	}
	catch (const std::exception &error)
	{
		std::cerr << "FAIL: " << error.what() << '\n';
		return 1;
	}
}
