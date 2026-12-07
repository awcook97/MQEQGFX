#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

namespace eqgfx::perf {

enum class Section : int
{
	StateSave,
	LineFX,
	Particles,
	Meshes,
	Volumes,
	Summons,
	BoneFx,
	ClassFx,
	SpellFx,
	CastSweep,
	NativeUiDraw,
	NativeUiPulse,
	UnitFrames,
	Count
};

inline const char* Name(Section s)
{
	switch (s)
	{
	case Section::StateSave:     return "device state save";
	case Section::Particles:     return "particles";
	case Section::LineFX:        return "line effects";
	case Section::Meshes:        return "wings, vines, shells";
	case Section::Volumes:       return "volumes, shimmer";
	case Section::Summons:       return "effects render (has the 3 above)";
	case Section::BoneFx:        return "bone effects pulse";
	case Section::ClassFx:       return "class effects pulse";
	case Section::SpellFx:       return "spell effects pulse";
	case Section::CastSweep:     return "cast tracking pulse";
	case Section::NativeUiDraw:  return "native ui draw";
	case Section::NativeUiPulse: return "native ui pulse";
	case Section::UnitFrames:    return "unit frames";
	default:                     return "?";
	}
}

struct Slot
{
	std::atomic<uint64_t> ns{ 0 };
	std::atomic<uint32_t> calls{ 0 };
	std::atomic<uint64_t> peakNs{ 0 };
};

inline Slot g_slots[static_cast<int>(Section::Count)];

inline void Add(Section s, uint64_t ns)
{
	Slot& slot = g_slots[static_cast<int>(s)];
	slot.ns.fetch_add(ns, std::memory_order_relaxed);
	slot.calls.fetch_add(1, std::memory_order_relaxed);
	uint64_t peak = slot.peakNs.load(std::memory_order_relaxed);
	while (ns > peak && !slot.peakNs.compare_exchange_weak(peak, ns, std::memory_order_relaxed)) {}
}

class Scope
{
public:
	explicit Scope(Section s) : m_section(s), m_start(std::chrono::steady_clock::now()) {}
	~Scope()
	{
		Add(m_section, static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
			std::chrono::steady_clock::now() - m_start).count()));
	}
	Scope(const Scope&) = delete;
	Scope& operator=(const Scope&) = delete;

private:
	Section                               m_section;
	std::chrono::steady_clock::time_point m_start;
};

struct Reading
{
	float msPerSecond = 0.0f;
	float usPerCall   = 0.0f;
	float peakUs      = 0.0f;
	float callsPerSec = 0.0f;
};

inline Reading g_readings[static_cast<int>(Section::Count)];

inline void Sample()
{
	using clock = std::chrono::steady_clock;
	static clock::time_point last = clock::now();
	const clock::time_point now = clock::now();
	const float seconds = std::chrono::duration<float>(now - last).count();
	if (seconds < 1.0f)
		return;
	last = now;
	for (int i = 0; i < static_cast<int>(Section::Count); ++i)
	{
		Slot& slot = g_slots[i];
		const uint64_t ns = slot.ns.exchange(0, std::memory_order_relaxed);
		const uint32_t calls = slot.calls.exchange(0, std::memory_order_relaxed);
		const uint64_t peak = slot.peakNs.exchange(0, std::memory_order_relaxed);
		Reading& r = g_readings[i];
		r.msPerSecond = static_cast<float>(ns) / 1.0e6f / seconds;
		r.usPerCall = calls ? static_cast<float>(ns) / 1.0e3f / calls : 0.0f;
		r.peakUs = static_cast<float>(peak) / 1.0e3f;
		r.callsPerSec = calls / seconds;
	}
}

} // namespace eqgfx::perf
