#include "../../MQEQGFX.h"

namespace eqgfx {

static ParticleGpuStats s_counting;
static ParticleGpuStats s_last;
static ParticleGpuStats s_total;

void NoteParticleGpuFrame(bool gated, const char* ungatedReason)
{
	if (gated)
		++s_counting.gatedFrames;
	else
		s_counting.ungatedReason = ungatedReason;
}

void NoteParticleGpuRejects(uint32_t count)
{
	s_counting.rejected += count;
	s_total.rejectedTotal += count;
}

void NoteParticleGpuDraw(uint32_t particles, uint32_t emitters, uint32_t draws)
{
	s_counting.particles += particles;
	s_counting.emitters += emitters;
	s_counting.draws += draws;
}

void SampleParticleGpuStats()
{
	if (s_counting.gatedFrames || s_counting.draws || *s_counting.ungatedReason)
		s_last = s_counting;
	s_last.rejectedTotal = s_total.rejectedTotal;
	s_counting = {};
}

ParticleGpuStats GetParticleGpuStats() { return s_last; }

} // namespace eqgfx
