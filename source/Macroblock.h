#pragma once

#include "Audio.h"
#include "Clock.h"
#include "Controls.h"
#include "PassBuffer.h"
#include "Sampling.h"

#include <FFGLSDK.h>

#include <string>

// After FFGLSDK.h, which is where FFUInt32 comes from.
#include "StoatworksAboutParams.h"

namespace macroblock
{
/**
	The plugin.

	One effect, five passes, three of them usually skipped. See Shaders.h for the
	chain and AGENTS.md for what the whole thing is claiming to be.

	------------------------------------------------ the one ordering rule

	The audio analysis runs before the lattice is computed, every frame, because
	the lattice is a function of it. That is the only ordering constraint in the
	file and it is worth stating because the tempting arrangement -- resolve the
	controls once, then modulate the result -- gives a frame of latency between
	the hit and the blocks, which at 60 fps is exactly the wrong side of
	noticeable.
*/
class MacroblockPlugin : public CFFGLPlugin
{
public:
	MacroblockPlugin();

	FFResult InitGL( const FFGLViewportStruct* viewport ) override;
	FFResult ProcessOpenGL( ProcessOpenGLStruct* input ) override;
	FFResult DeInitGL() override;

	FFResult SetFloatParameter( unsigned int index, float value ) override;
	float GetFloatParameter( unsigned int index ) override;

	FFResult SetTime( double time ) override;

	char* GetTextParameter( unsigned int index ) override;

	/// Declared only so the About line can accept its own default.
	/// `instantiateGL` pushes every declared default back through the setters on
	/// a fresh instance and deletes the instance if one fails, and
	/// CFFGLPlugin's SetTextParameter is a stub that returns exactly that
	/// failure -- so without this override no real host can load the plugin,
	/// while every offline harness here carries on passing.
	FFResult SetTextParameter( unsigned int index, const char* value ) override;

	/// The settings the last rendered frame actually used, audio modulation
	/// included. The harness reads this to find out what a control did; nothing
	/// in the plugin's own operation touches it.
	const controls::Settings& LastSettings() const
	{
		return lastSettings;
	}

	/// The lattices the last frame used. Same purpose.
	const sampling::Grid& LastChromaGrid() const
	{
		return lastChroma;
	}
	const sampling::Grid& LastLumaGrid() const
	{
		return lastLuma;
	}

	/// The analyser, so the harness can drive it with a synthetic spectrum and
	/// check what comes out without going through a host.
	audio::Analyser& Analyser()
	{
		return analyser;
	}

	/// Force the clock's unit instead of measuring it. The harness renders as
	/// fast as the GPU allows, so there is nothing for the measurement to
	/// measure.
	/// The parameter ids a preset covers, for the offline host-behaviour check.
	static const unsigned int* PresetParamIDsForTest( int& count );

	void SetClockScaleForTest( double scale )
	{
		clock.SetScaleForTest( scale );
	}

	/// How many times the pass buffers have been (re)allocated: the two rows
	/// buffers, and the two grids. The harness counts these; nothing else
	/// reads them.
	unsigned int RowsAllocationsForTest() const
	{
		return chromaRows.Allocations() + lumaRows.Allocations();
	}
	unsigned int GridAllocationsForTest() const
	{
		return chromaGrid.Allocations() + lumaGrid.Allocations();
	}

	/// Size every buffer exactly to its lattice and reallocate on any change --
	/// the policy before 0.1.5 -- instead of growing them. The harness renders
	/// both ways and requires the same picture to the bit.
	void SetExactBuffersForTest( bool exact )
	{
		exactBuffers = exact;
	}

private:
	controls::HostValues hostValues() const;
	bool compileShaders();
	void applyPreset( int presetIndex );

	/// The value `presetIndex` holds for `id`, or -1 if that preset does not
	/// cover it. `presetIndex` is 1-based; 0 is Custom and covers nothing.
	float presetValue( int presetIndex, unsigned int id ) const;

	/// Is this the HOST restating a value rather than the operator moving a
	/// slider? Records `value` as the host's latest word either way.
	bool hostIsRestatingItself( unsigned int index, float value );

	/// Record the current params[] as the host's opening position. Must run
	/// before applyPreset can, or the preset's own values become the host's
	/// supposed last word -- see the note on hostSaid below.
	void seedHostSaid();

	/// Make room in every buffer this frame needs, at these lattices. Called
	/// once per frame before anything binds a texture, and a no-op unless a
	/// lattice has outgrown its buffers.
	///
	/// Grow-only, because audio moves the lattice nearly every frame and a
	/// buffer sized exactly to it was a reallocation nearly every frame. The
	/// rows buffers grow to a power of two across by the frame's height, and
	/// so do the grids under Blocky. Under Smooth (`smooth`) the grids stay
	/// sized to the lattice, because the sampler's bilinear filter is the one
	/// reader whose answer depends on the size of the texture -- see the
	/// definition.
	///
	/// All of it up front, never mid-chain: `FFGLFBO::Initialise` sizes its
	/// colour texture under a scoped binding, and every `ffglex::Scoped*`
	/// binding clears to 0 on scope exit rather than restoring what was there --
	/// so allocating between passes silently unbinds the texture the current
	/// pass is reading. The symptom is the dangerous part: correct on every
	/// frame except the one that allocates.
	bool ensureBuffers( const sampling::Grid& chroma, bool chromaActive,
	                    const sampling::Grid& luma, bool lumaActive, bool smooth );

	/// One lattice, reduced into `grid`. `rows` is the intermediate.
	void reduce( ProcessOpenGLStruct* pGL, GLuint sourceTexture, const sampling::Grid& lattice,
	             const controls::Settings& set, PassBuffer& rows, PassBuffer& grid );

	void releaseBuffers();

	float params[ controls::PT_COUNT ] = {};

	/// What the HOST last said, which is not the same thing as what the plugin
	/// is rendering with -- and not the same thing as hostValues(), which packs
	/// params[] into the shared control struct. The host owns parameter state
	/// and carries on pushing the values it still believes in, or hands back a
	/// rounded copy of ours, and neither is an operator edit. Comparing an
	/// incoming value against params[] alone cannot tell those apart, so a
	/// preset dropped straight back to Custom on the host's own echo.
	float hostSaid[ controls::PT_COUNT ] = {};
	bool hostSaidSeeded                  = false;

	ffglex::FFGLShader reduceXShader;
	ffglex::FFGLShader reduceYShader;
	ffglex::FFGLShader compositeShader;

	ffglex::FFGLScreenQuad quad;

	PassBuffer chromaRows;
	PassBuffer chromaGrid;
	PassBuffer lumaRows;
	PassBuffer lumaGrid;

	/// The pre-0.1.5 buffer policy, for the harness. See SetExactBuffersForTest.
	bool exactBuffers = false;

	Clock clock;
	audio::Analyser analyser;
	double lastHostTime = -1.0;

	controls::Settings lastSettings;
	sampling::Grid lastChroma;
	sampling::Grid lastLuma;

	std::string aboutText;
};

} // namespace macroblock
