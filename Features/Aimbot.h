#pragma once

#include <algorithm>
#include <cmath>
#include <cfloat>
#include <Windows.h>
#include <chrono>
#include <vector>
#include <string>
#include <map>
#include <unordered_map>

#include "../Memory/manager.h"
#include "../SDK/SDK.h"
#include "../globals.h"
#include "../Utils/structures.h"
#include "../options.h"
#include "../scanner/Scanner.h"
#include "../Renderer/W2S.h"
#include "../Renderer/imgui/imgui.h"
#include "../Renderer/imgui/KeyBind.h"
#include "../Offsets/offsets.h"
#include <Xinput.h>
#pragma comment(lib, "Xinput9_1_0.lib")

// Forward declaration and helper functions
inline bool IsValidRobloxTarget(const RobloxPlayer& target)
{
	if (!target.address || !target.Character.address) return false;
	if (!target.HumanoidRootPart.address) return false;

	// Check if player is alive
	if (target.Humanoid.address && target.Health <= 0) return false;

	// Check if target is in a valid state (not respawning, etc)
	if (target.Humanoid.address) {
		// Check for common Roblox death states
		int state = Memory->read<int>(target.Humanoid.address + offsets::HumanoidState);
		if (state == 0 || state == 1) return false; // Dead or respawning
	}

	return true;
}

inline Vectors::Vector3 GetTargetPosition(const RobloxPlayer& player)
{
	auto hrp_pos = const_cast<RobloxInstance&>(player.HumanoidRootPart).Position();
	if (!player.HumanoidRootPart.address) {
		return { 0.0f, 0.0f, 0.0f };
	}

	int targetBone = Options::Aimbot::TargetBone;

	switch (targetBone)
	{
	case 0:
		return player.Head.address ? const_cast<RobloxInstance&>(player.Head).Position() : hrp_pos;
	case 1:
		if (player.Upper_Torso.address) return const_cast<RobloxInstance&>(player.Upper_Torso).Position();
		if (player.Torso.address) return const_cast<RobloxInstance&>(player.Torso).Position();
		return hrp_pos;
	case 2:
		return hrp_pos;
	default:
		return player.Head.address ? const_cast<RobloxInstance&>(player.Head).Position() : hrp_pos;
	}
}

// Camlock subject override tracking
inline uintptr_t g_savedCameraSubject = 0;
inline bool g_subjectOverridden = false;
inline bool g_camlockActive = false;

// Unified sticky target state
inline RobloxPlayer g_stickyTarget;
inline bool g_hasStickyTarget = false;
inline auto g_lastStickyTime = std::chrono::steady_clock::now();
inline auto g_lastTargetSwitchTime = std::chrono::steady_clock::now();
inline auto g_lastValidTargetTime = std::chrono::steady_clock::now();

inline void ClearStickyTarget()
{
	g_hasStickyTarget = false;
	g_stickyTarget = RobloxPlayer();
}

inline RobloxPlayer GetClosestPlayer()
{
	RobloxPlayer target;
	auto localTeam = Globals::Roblox::LocalPlayer.Team();
	auto localHRP = Globals::Roblox::LocalPlayer.Character().FindFirstChild("HumanoidRootPart");

	// Safety check - if local player is invalid, don't aim
	if (!localHRP.address) {
		ClearStickyTarget();
		return RobloxPlayer();
	}

	ImVec2 mousePos = ImGui::GetIO().MousePos; // overlay/client coordinates

	auto currentTime = std::chrono::steady_clock::now();
	auto timeSinceLastSwitch = std::chrono::duration_cast<std::chrono::milliseconds>(currentTime - g_lastTargetSwitchTime).count();
	auto timeSinceLastValid = std::chrono::duration_cast<std::chrono::milliseconds>(currentTime - g_lastValidTargetTime).count();

	// Enhanced sticky target validation
	if (g_hasStickyTarget && g_stickyTarget.address != 0) {
		if (IsValidRobloxTarget(g_stickyTarget)) {
			auto stickyTargetPos3D = GetTargetPosition(g_stickyTarget);
			float stickyDistance3D = (stickyTargetPos3D - localHRP.Position()).Magnitude();

			// Enhanced break distance calculation
			float baseBreakDist = Options::Aimbot::StickyBreakDistance;
			float lockModeMultiplier = (Options::Aimbot::LockMode == 1) ? 2.5f : 1.75f;
			float breakDist = baseBreakDist * lockModeMultiplier;

			if (stickyDistance3D <= breakDist) {
				auto stickyTargetPos2D = WorldToScreen(stickyTargetPos3D);
				if (stickyTargetPos2D.x != -1.0f) {
					float stickyDistance2D = stickyTargetPos2D.Distance({ mousePos.x, mousePos.y });

					// Enhanced sticky radius logic
					float effectiveStickyRadius = Options::Aimbot::StickyRadius;
					if (Options::Aimbot::LockMode == 1) effectiveStickyRadius *= 1.5f; // Camlock gets more tolerance

					if (stickyDistance2D <= effectiveStickyRadius) {
						// Target is within sticky range, keep it
						g_lastStickyTime = currentTime;
						g_lastValidTargetTime = currentTime;
						return g_stickyTarget;
					}
					else {
						// Target is outside sticky range, check break time
						auto timeSinceSticky = std::chrono::duration_cast<std::chrono::milliseconds>(currentTime - g_lastStickyTime).count();
						if (timeSinceSticky > Options::Aimbot::StickyBreakTime) {
							ClearStickyTarget();
						}
						else {
							// Still within break time, keep target
							return g_stickyTarget;
						}
					}
				}
			}
			else {
				// Target too far, break sticky
				ClearStickyTarget();
			}
		}
		else {
			// Target invalid, clear it
			ClearStickyTarget();
		}
	}

	// Find the closest player to cursor using simple distance calculation
	float closestDistance = FLT_MAX;
	Vectors::Vector3 localPos = localHRP.Position();

	for (auto& player : Globals::Caches::CachedPlayerObjects)
	{
		// Skip self
		if (player.address == Globals::Roblox::LocalPlayer.address) continue;

		// Skip team members if team check is enabled
		if (Options::Aimbot::TeamCheck && player.Team.address == localTeam.address) continue;

		// Basic validation - check if player has essential components
		if (!player.Character.address || !player.HumanoidRootPart.address) continue;

		// Check if player is alive (basic check)
		if (player.Humanoid.address && player.Health <= 0) continue;

		// Range check
		auto targetPos3D = GetTargetPosition(player);
		float distance3D = (targetPos3D - localPos).Magnitude();
		if (distance3D > Options::Aimbot::Range) continue;

		// Screen position check
		auto targetPos2D = WorldToScreen(targetPos3D);
		if (targetPos2D.x == -1.0f) continue; // Not on screen

		// FOV check (except for camlock mode)
		if (Options::Aimbot::LockMode != 1) {
			float distance2D = targetPos2D.Distance({ mousePos.x, mousePos.y });
			float effectiveFOV = Options::Aimbot::SilentAim ? (Options::Aimbot::FOV * 2.0f) : Options::Aimbot::FOV;

			// For third-person mouselock, be more lenient with FOV to allow better target selection
			if (Options::Aimbot::LockMode == 0) {
				effectiveFOV *= 1.5f; // 50% larger FOV for mouselock
			}

			if (distance2D > effectiveFOV) continue;
		}

		// Calculate distance to cursor (primary factor)
		float cursorDistance = targetPos2D.Distance({ mousePos.x, mousePos.y });

		if (cursorDistance < closestDistance) {
			closestDistance = cursorDistance;
			target = player;
		}
	}

	// Set new sticky target if we found a valid target
	if (target.address != 0) {
		// Check if we should switch from current sticky target
		if (g_hasStickyTarget && g_stickyTarget.address != 0) {
			auto currentTargetPos3D = GetTargetPosition(g_stickyTarget);
			auto currentTargetPos2D = WorldToScreen(currentTargetPos3D);

			if (currentTargetPos2D.x != -1.0f) {
				float currentCursorDistance = currentTargetPos2D.Distance({ mousePos.x, mousePos.y });

				// Only switch if new target is significantly closer to cursor
				if (closestDistance < currentCursorDistance * Options::Aimbot::StickySwitchThreshold) {
					// Check switch delay
					if (timeSinceLastSwitch >= Options::Aimbot::StickySwitchDelay) {
						g_stickyTarget = target;
						g_hasStickyTarget = true;
						g_lastStickyTime = currentTime;
						g_lastTargetSwitchTime = currentTime;
						g_lastValidTargetTime = currentTime;
					}
					return g_stickyTarget; // Keep current target if switch delay not met
				}
				else {
					return g_stickyTarget; // Keep current target
				}
			}
		}
		else {
			// No current sticky target, set new one
			g_stickyTarget = target;
			g_hasStickyTarget = true;
			g_lastStickyTime = currentTime;
			g_lastTargetSwitchTime = currentTime;
			g_lastValidTargetTime = currentTime;
		}
	}
	else {
		// No valid target found
		if (timeSinceLastValid > 2000) { // 2 seconds without valid target
			ClearStickyTarget();
		}
	}

	return target;
}

inline void PerformMouseAim(const RobloxPlayer& target, const ImVec2& currentPos, float deltaTime)
{
	if (target.address == 0) return;

	auto aimPosition3D = GetTargetPosition(target);

	// Enhanced target prediction for moving targets (stable per-target)
	if (target.HumanoidRootPart.address && Options::Aimbot::EnhancedPrediction) {
		static std::unordered_map<uintptr_t, Vectors::Vector3> lastPosByTarget;
		static std::unordered_map<uintptr_t, std::chrono::steady_clock::time_point> lastTimeByTarget;
		auto now = std::chrono::steady_clock::now();
		auto itPos = lastPosByTarget.find(target.address);
		auto itTime = lastTimeByTarget.find(target.address);
		if (itPos != lastPosByTarget.end() && itTime != lastTimeByTarget.end()) {
			auto timeDiff = std::chrono::duration_cast<std::chrono::milliseconds>(now - itTime->second).count();
			if (timeDiff > 0) {
				Vectors::Vector3 velocity = (aimPosition3D - itPos->second) * (1000.0f / timeDiff);
				// Predict ~15ms ahead for better accuracy
				aimPosition3D += velocity * 0.015f;
			}
		}
		lastPosByTarget[target.address] = aimPosition3D;
		lastTimeByTarget[target.address] = now;
	}

	auto targetPos2D = WorldToScreen(aimPosition3D);

	if (targetPos2D.x == -1.0f) return;

	// If Silent Aim is enabled, we set CurrentTarget and implement bullet redirection
	if (Options::Aimbot::SilentAim)
	{
		Options::Aimbot::CurrentTarget = target;

		// Aggressive silent aim - redirect bullets to target even if not perfectly on crosshair
		if (target.address != 0) {
			auto targetPos3D = GetTargetPosition(target);
			auto targetPos2D_sa = WorldToScreen(targetPos3D);

			if (targetPos2D_sa.x != -1.0f) {
				float distance2D = targetPos2D_sa.Distance({ currentPos.x, currentPos.y });

				// Blatant silent aim - redirect bullets to any target within FOV
				if (distance2D <= Options::Aimbot::FOV * 1.5f) {
					// Set the target for bullet redirection
					Options::Aimbot::CurrentTarget = target;

					// Optional: Add slight mouse movement towards target for more natural look
					if (distance2D > 20.0f) {
						float moveX = (targetPos2D_sa.x - currentPos.x) * 0.1f;
						float moveY = (targetPos2D_sa.y - currentPos.y) * 0.1f;

						INPUT input = { 0 };
						input.type = INPUT_MOUSE;
						input.mi.dwFlags = MOUSEEVENTF_MOVE;
						input.mi.dx = static_cast<LONG>(moveX);
						input.mi.dy = static_cast<LONG>(moveY);
						SendInput(1, &input, sizeof(INPUT));
					}
				}
			}
		}
		return;
	}

	float dx = targetPos2D.x - currentPos.x;
	float dy = targetPos2D.y - currentPos.y;

	if (std::abs(dx) < 0.5f && std::abs(dy) < 0.5f) return;

	float moveX, moveY;

	// Make mousellock stronger: reduce smoothing in both modes (camlock strongest)
	float effectiveSmoothness = Options::Aimbot::LockMode == 1 ? (Options::Aimbot::Smoothness * 0.35f) : (Options::Aimbot::Smoothness * 0.6f);

	if (effectiveSmoothness <= 1.0f)
	{
		// Instant snap when smoothness is very low
		moveX = dx;
		moveY = dy;
	}
	else
	{
		float timeConstant = effectiveSmoothness / 1400.0f; // more responsive lock
		float factor = 1.0f - expf(-deltaTime / timeConstant);
		moveX = dx * factor;
		moveY = dy * factor;
	}

	INPUT input = { 0 };
	input.type = INPUT_MOUSE;
	input.mi.dwFlags = MOUSEEVENTF_MOVE;
	input.mi.dx = static_cast<LONG>(moveX);
	input.mi.dy = static_cast<LONG>(moveY);

	SendInput(1, &input, sizeof(INPUT));
}

inline void PerformCamlock(const RobloxPlayer& target, float deltaTime)
{
	if (target.address == 0 || Globals::Roblox::Camera.address == 0) return;

	auto aimPosition3D = GetTargetPosition(target);
	if (target.HumanoidRootPart.address && Options::Aimbot::EnhancedPrediction) {
		static std::unordered_map<uintptr_t, Vectors::Vector3> lastPosByTarget;
		static std::unordered_map<uintptr_t, std::chrono::steady_clock::time_point> lastTimeByTarget;
		auto now = std::chrono::steady_clock::now();
		auto itPos = lastPosByTarget.find(target.address);
		auto itTime = lastTimeByTarget.find(target.address);
		if (itPos != lastPosByTarget.end() && itTime != lastTimeByTarget.end()) {
			auto timeDiff = std::chrono::duration_cast<std::chrono::milliseconds>(now - itTime->second).count();
			if (timeDiff > 0) {
				Vectors::Vector3 velocity = (aimPosition3D - itPos->second) * (1000.0f / timeDiff);
				aimPosition3D += velocity * 0.015f;
			}
		}
		lastPosByTarget[target.address] = aimPosition3D;
		lastTimeByTarget[target.address] = now;
	}

	// Get current camera position
	Vectors::Vector3 camPos = Memory->read<Vectors::Vector3>(Globals::Roblox::Camera.address + offsets::CameraPos);

	// Calculate direction to target
	Vectors::Vector3 direction = (aimPosition3D - camPos).Normalized();

	// Convert direction to camera rotation (pitch and yaw)
	float yaw = atan2f(direction.x, direction.z);
	float pitch = -asinf(direction.y);

	// Apply smoothing with initialization to current camera rotation to avoid jumps
	static bool initialized = false;
	static float currentYaw = 0.0f;
	static float currentPitch = 0.0f;
	if (!initialized) {
		currentYaw = Memory->read<float>(Globals::Roblox::Camera.address + offsets::CameraRotation);
		currentPitch = Memory->read<float>(Globals::Roblox::Camera.address + offsets::CameraRotation + 4);
		initialized = true;
	}

	float effectiveSmoothness = (Options::Aimbot::Smoothness * 0.35f);
	float timeConstant = effectiveSmoothness <= 1.0f ? 0.0f : (effectiveSmoothness / 1400.0f);
	float factor = effectiveSmoothness <= 1.0f ? 1.0f : (1.0f - expf(-deltaTime / timeConstant));
	if (factor < 0.0f) factor = 0.0f; if (factor > 1.0f) factor = 1.0f;

	currentYaw += (yaw - currentYaw) * factor;
	currentPitch += (pitch - currentPitch) * factor;

	// Write camera rotation directly
	Memory->write<float>(Globals::Roblox::Camera.address + offsets::CameraRotation, currentYaw);
	Memory->write<float>(Globals::Roblox::Camera.address + offsets::CameraRotation + 4, currentPitch);
}

// Bullet redirection for silent aim
inline void RedirectBulletToTarget()
{
	if (!Options::Aimbot::SilentAim || Options::Aimbot::CurrentTarget.address == 0) return;

	// Get target position
	auto targetPos3D = GetTargetPosition(Options::Aimbot::CurrentTarget);
	auto targetPos2D = WorldToScreen(targetPos3D);

	if (targetPos2D.x == -1.0f) return;

	// Get current cursor position in overlay coords
	ImVec2 mousePos = ImGui::GetIO().MousePos;

	float distance2D = targetPos2D.Distance({ mousePos.x, mousePos.y });

	// Only redirect if target is within FOV
	if (distance2D <= Options::Aimbot::FOV * 1.5f) {
		// For now, we'll use a more aggressive approach by temporarily moving the cursor to the target when shooting
		static bool isRedirecting = false;
		static POINT originalPos;

		if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) { // Left mouse button pressed (shooting)
			if (!isRedirecting) {
				// Store original cursor position (screen space)
				GetCursorPos(&originalPos);
				isRedirecting = true;

				// Move cursor to target for bullet redirection (assumes WorldToScreen returns screen-space overlay)
				SetCursorPos(static_cast<int>(targetPos2D.x), static_cast<int>(targetPos2D.y));
			}
		}
		else {
			if (isRedirecting) {
				// Restore original cursor position
				SetCursorPos(originalPos.x, originalPos.y);
				isRedirecting = false;
			}
		}
	}
}

inline void RunAimbot(ImDrawList* drawList)
{
	static auto last_frame_time = std::chrono::steady_clock::now();
	auto current_time = std::chrono::steady_clock::now();
	float deltaTime = std::chrono::duration_cast<std::chrono::microseconds>(current_time - last_frame_time).count() / 1000000.0f;
	last_frame_time = current_time;

	if (deltaTime > 0.1f) deltaTime = 0.1f;

	ImVec2 mousePos = ImGui::GetIO().MousePos;

	if (Options::Aimbot::ShowFOV)
	{
		ImColor FOVColor = ImColor(Options::Aimbot::FOVColor[0], Options::Aimbot::FOVColor[1], Options::Aimbot::FOVColor[2]);

		// Draw FOV circle outline
		drawList->AddCircle(ImVec2(mousePos.x, mousePos.y), Options::Aimbot::FOV, FOVColor, 0, 2.0f);

		// Draw FOV circle fill if enabled
		if (Options::Aimbot::FOVFill)
		{
			ImColor FOVFillColor = ImColor(Options::Aimbot::FOVColor[0], Options::Aimbot::FOVColor[1], Options::Aimbot::FOVColor[2], Options::Aimbot::FOVFillAlpha);
			drawList->AddCircleFilled(ImVec2(mousePos.x, mousePos.y), Options::Aimbot::FOV, FOVFillColor, 0);
		}
	}

	static bool aimbotToggled = false;
	static bool wasPressed = false;
	// Build activation from main key plus optional combo checkboxes and controller
	bool isKeyPressed = KeyBind::IsPressed(Options::Aimbot::AimbotKey);
	if (Options::Aimbot::UseRMB) isKeyPressed = isKeyPressed || (GetAsyncKeyState(VK_RBUTTON) & 0x8000);
	if (Options::Aimbot::UseLMB) isKeyPressed = isKeyPressed || (GetAsyncKeyState(VK_LBUTTON) & 0x8000);
	if (Options::Aimbot::UseShift) isKeyPressed = isKeyPressed || (GetAsyncKeyState(VK_SHIFT) & 0x8000);
	if (Options::Aimbot::UseAlt) isKeyPressed = isKeyPressed || (GetAsyncKeyState(VK_MENU) & 0x8000);
	if (Options::Misc::ControllerEnable) {
		XINPUT_STATE st{};
		if (XInputGetState(0, &st) == ERROR_SUCCESS) {
			bool ltHeld = st.Gamepad.bLeftTrigger > (BYTE)(Options::Misc::ControllerDeadzone * 255.0f);
			bool rbHeld = (st.Gamepad.wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0;
			if (Options::Misc::ControllerAimbotOnLT) isKeyPressed = isKeyPressed || ltHeld;
			if (Options::Misc::ControllerAimbotOnRB) isKeyPressed = isKeyPressed || rbHeld;
		}
	}

	if (Options::Aimbot::AimKeyMode == 1 && isKeyPressed && !wasPressed)
		aimbotToggled = !aimbotToggled;

	wasPressed = isKeyPressed;

	bool shouldAim = (Options::Aimbot::AimKeyMode == 0 && isKeyPressed) || (Options::Aimbot::AimKeyMode == 1 && aimbotToggled);

	if (!shouldAim)
	{
		// Clear sticky target when aimbot is disabled to prevent stuck targeting
		ClearStickyTarget();
		// Reset camlock state
		g_camlockActive = false;
		// Clear silent-aim target
		Options::Aimbot::CurrentTarget = RobloxPlayer();
		return;
	}

	RobloxPlayer finalTarget = GetClosestPlayer();

	if (finalTarget.address != 0)
	{
		if (Options::Aimbot::LockMode == 1)
			PerformCamlock(finalTarget, deltaTime);
		else
			PerformMouseAim(finalTarget, mousePos, deltaTime);

		// Bullet redirection for silent aim
		RedirectBulletToTarget();

		// Auto-shoot functionality
		if (Options::Aimbot::AutoShoot) {
			static auto lastShootTime = std::chrono::steady_clock::now();
			auto currentTime = std::chrono::steady_clock::now();
			auto timeSinceLastShoot = std::chrono::duration_cast<std::chrono::milliseconds>(currentTime - lastShootTime).count();

			if (timeSinceLastShoot >= Options::Aimbot::AutoShootDelay) {
				// Simulate left mouse click for shooting
				INPUT shootInput = { 0 };
				shootInput.type = INPUT_MOUSE;
				shootInput.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
				SendInput(1, &shootInput, sizeof(INPUT));

				// Small delay then release
				Sleep(10);
				shootInput.mi.dwFlags = MOUSEEVENTF_LEFTUP;
				SendInput(1, &shootInput, sizeof(INPUT));

				lastShootTime = currentTime;
			}
		}
	}
	else
	{
		// Reset camlock state
		g_camlockActive = false;
		// Ensure silent-aim target cleared
		Options::Aimbot::CurrentTarget = RobloxPlayer();
	}
}

// Misc functions for movement and visual modifications
inline void ApplyMovementMods()
{
	if (!Options::Misc::EnableMovementMods) return;

	auto localPlayer = Globals::Roblox::LocalPlayer;
	if (!localPlayer.address) return;

	auto character = localPlayer.Character();
	if (!character.address) return;

	auto humanoid = character.FindFirstChild("Humanoid");
	if (!humanoid.address) return;

	// Checkbox-based movement mods
	const float baseWalk = 16.0f;
	const float baseJump = 50.0f;
	float desiredWalk = Options::Misc::SpeedBoost ? Options::Misc::SpeedAmount : baseWalk;
	float desiredJump = Options::Misc::HighJump ? Options::Misc::JumpAmount : baseJump;

	humanoid.SetWalkspeed(desiredWalk);
	humanoid.SetJumpPower(desiredJump);
}

inline void RunMiscMods()
{
	ApplyMovementMods();
	// Visual modifications (rainbow, FPS, player count)
	if (Options::Misc::RainbowMode || Options::Misc::ShowFPS || Options::Misc::ShowPlayerCount)
	{
		ImDrawList* drawList = ImGui::GetBackgroundDrawList();

		// Rainbow accent updates
		if (Options::Misc::RainbowMode)
		{
			static float rainbowHue = 0.0f;
			rainbowHue += 0.0015f; // speed
			if (rainbowHue > 1.0f) rainbowHue = 0.0f;

			float r, g, b;
			ImGui::ColorConvertHSVtoRGB(rainbowHue, 0.8f, 1.0f, r, g, b);

			// Update a few accent colors each frame
			ImGuiStyle& style = ImGui::GetStyle();
			style.Colors[ImGuiCol_CheckMark] = ImVec4(r, g, b, 1.0f);
			style.Colors[ImGuiCol_Button] = ImVec4(r, g, b, 1.0f);
			style.Colors[ImGuiCol_ButtonHovered] = ImVec4(r, g, b, 0.85f);
			style.Colors[ImGuiCol_ButtonActive] = ImVec4(r, g, b, 0.95f);
			style.Colors[ImGuiCol_SliderGrab] = ImVec4(r, g, b, 1.0f);
			style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(r, g, b, 1.0f);

			// Optionally tint ESP colors
			Options::ESP::BoxColor[0] = r; Options::ESP::BoxColor[1] = g; Options::ESP::BoxColor[2] = b;
			Options::ESP::NameColor[0] = r; Options::ESP::NameColor[1] = g; Options::ESP::NameColor[2] = b;
			Options::ESP::SkeletonColor[0] = r; Options::ESP::SkeletonColor[1] = g; Options::ESP::SkeletonColor[2] = b;
		}

		// Overlay positions
		const ImVec2 margin = ImVec2(10.0f, 10.0f);
		ImVec2 screenTL = ImVec2(margin.x, margin.y);

		// Draw FPS
		if (Options::Misc::ShowFPS)
		{
			float fps = ImGui::GetIO().Framerate;
			char buf[64];
			snprintf(buf, sizeof(buf), "FPS: %.0f", fps);
			drawList->AddText(screenTL, IM_COL32(255, 255, 255, 220), buf);
			screenTL.y += 18.0f;
		}

		// Draw Player Count
		if (Options::Misc::ShowPlayerCount)
		{
			size_t count = Globals::Caches::CachedPlayerObjects.size();
			char buf[64];
			snprintf(buf, sizeof(buf), "Players: %zu", count);
			drawList->AddText(screenTL, IM_COL32(200, 220, 255, 220), buf);
			screenTL.y += 18.0f;
		}
	}
}

