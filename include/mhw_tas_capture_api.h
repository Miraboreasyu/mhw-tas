#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

inline constexpr const char* kMhwTasCaptureServiceName = "mhw.tas.capture";
inline constexpr std::uint32_t kMhwTasCaptureApiVersion = 1U;
inline constexpr std::uint64_t kMhwTasCaptureInvalidToken = 0ULL;

#pragma pack(push, 8)

struct MhwTasCaptureCallbacksV1 {
    std::uint32_t structSize;
    std::uint32_t apiVersion;
    void (__fastcall *onPostMainMove)(std::uintptr_t mhMain, void* user);
    void (__fastcall *onPostCmdCtrl)(std::uintptr_t cmdCtrl, void* user);
    void (__fastcall *onPostMoveLine)(std::uintptr_t sUnit, std::uint32_t lineIdx, void* user);
    void (__fastcall *onPostContacts)(std::uintptr_t objCol, void* user);
    void* user;
    void (__fastcall *onPreActiveTick)(std::uintptr_t mhMain, void* user);
};

struct MhwTasCaptureServiceV1 {
    std::uint32_t structSize;
    std::uint32_t apiVersion;
    bool (__fastcall *registerObserver)(const MhwTasCaptureCallbacksV1* cbs, std::uint64_t* outToken);
    bool (__fastcall *unregisterObserver)(std::uint64_t token);
};

#pragma pack(pop)

static_assert(std::is_standard_layout_v<MhwTasCaptureCallbacksV1>);
static_assert(std::is_trivially_copyable_v<MhwTasCaptureCallbacksV1>);
static_assert(sizeof(MhwTasCaptureCallbacksV1) == 56U);
static_assert(offsetof(MhwTasCaptureCallbacksV1, structSize) == 0U);
static_assert(offsetof(MhwTasCaptureCallbacksV1, apiVersion) == 4U);
static_assert(offsetof(MhwTasCaptureCallbacksV1, onPostMainMove) == 8U);
static_assert(offsetof(MhwTasCaptureCallbacksV1, onPostCmdCtrl) == 16U);
static_assert(offsetof(MhwTasCaptureCallbacksV1, onPostMoveLine) == 24U);
static_assert(offsetof(MhwTasCaptureCallbacksV1, onPostContacts) == 32U);
static_assert(offsetof(MhwTasCaptureCallbacksV1, user) == 40U);
static_assert(offsetof(MhwTasCaptureCallbacksV1, onPreActiveTick) == 48U);

static_assert(std::is_standard_layout_v<MhwTasCaptureServiceV1>);
static_assert(std::is_trivially_copyable_v<MhwTasCaptureServiceV1>);
static_assert(sizeof(MhwTasCaptureServiceV1) == 24U);
static_assert(offsetof(MhwTasCaptureServiceV1, structSize) == 0U);
static_assert(offsetof(MhwTasCaptureServiceV1, apiVersion) == 4U);
static_assert(offsetof(MhwTasCaptureServiceV1, registerObserver) == 8U);
static_assert(offsetof(MhwTasCaptureServiceV1, unregisterObserver) == 16U);

inline constexpr std::size_t kMhwTasCaptureServiceV1MinSize =
    offsetof(MhwTasCaptureServiceV1, unregisterObserver) +
    sizeof(MhwTasCaptureServiceV1::unregisterObserver);


inline constexpr bool MhwTasCapture_IsWhitelistMoveLine(std::uint32_t lineIdx) noexcept {
    return lineIdx == 6U || lineIdx == 8U || lineIdx == 10U || lineIdx == 14U;
}
