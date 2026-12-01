#pragma once
#include <cstdint>
namespace scripthookv_ce::graphics::dxgi26100 {
// Actual saved GTA receiver, not a dummy vtable. Windows 10.0.26100.9711.
inline constexpr std::uintptr_t PresentTable = 0xcd688, PresentSlot = 0xcd6c8, Present = 0x19000;
inline constexpr unsigned PresentBytes = 0x48f, Timestamp = 0x43e01dcb, ImageSize = 0x13b000;
inline constexpr char FileSha256[] = "4225e13f27a4f3a4a4738e64a57fa0949d8589f317fc6f8ec194b3a4d394a528";
inline constexpr char PresentSha256[] = "927480275a7ec7ff5fc5b7519b90cbe1565e6a1dde1ad502cea102f8dbc67104";
} // namespace scripthookv_ce::graphics::dxgi26100
