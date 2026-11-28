#pragma once

#include <FFGLSDK.h>

namespace macroblock
{
/**
    An off-screen buffer for one stage of the chain.

    Three things on top of the SDK's FFGLFBO.

    **It reallocates only when it has to.** `Reserve()` is called every frame
    and only ever grows the buffer, so it is a no-op on almost all of them.
    Macroblock's buffers are sized off the LATTICE, not the composition -- a
    reduction is one texel per cell -- and with audio driving the block size
    the cell count changes nearly every frame. Sized exactly, as `Ensure()`
    does, that destroyed and recreated two to four framebuffers per frame for
    as long as the music played. Grown instead, a buffer settles at the largest
    lattice it has been asked for, and the passes draw into the corner of it
    the lattice needs. That is only safe for a buffer read by integer texel;
    MacroblockPlugin::ensureBuffers says which are, and why the other is not.

    **It actually frees its colour texture.** `ffglex::FFGLFBO::Release()`
    deletes the framebuffer and the depth renderbuffer, then tests
    `depthBufferID` a second time where it plainly meant `colorTextureID` -- so
    the colour texture is leaked on every release (SDK b1afaf9, `FFGLFBO.cpp`).

    ---------------------------------------------------------------- the trap

    `FFGLFBO::Initialise` sizes its new colour texture inside a
    `ScopedTextureBinding`, and every `ffglex::Scoped*` binding **clears to 0 on
    scope exit rather than restoring** -- so allocating a buffer silently
    unbinds whatever was on the active texture unit. Anything that binds its
    input before calling `Ensure()` or `Reserve()` reads texture 0 for exactly
    the frames on which an allocation happened: the frame after load, and one
    frame each time a buffer grows. Correct on every frame except those.

    Macroblock is safe by construction -- `ProcessOpenGL` makes every
    allocation before it binds anything -- and both calls also save and restore
    `GL_TEXTURE_BINDING_2D` so that stops being a thing a future edit can undo
    by moving one line.

    **It has no depth buffer.** `FFGLFBO::Initialise()` always attaches a
    24-bit depth renderbuffer the size of the picture, and nothing here draws
    with depth: at 4K that is about 32 MB a buffer for nothing. Both calls
    allocate through InitialiseColourOnly() instead, the same steps with the
    colour texture alone.
*/
class PassBuffer : public ffglex::FFGLFBO
{
public:
	~PassBuffer();

	/// Allocate at exactly this size and format, reusing the existing buffer
	/// only if it already matches. Newly allocated buffers are cleared: a pass
	/// that reads a buffer before anything has written it reads this.
	///
	/// Every change of size is a reallocation. That was the policy for every
	/// buffer here until 0.1.5; it is still the one for Smooth's grids (see
	/// MacroblockPlugin::ensureBuffers), and it is how the harness renders the
	/// old way to compare against -- MacroblockPlugin::SetExactBuffersForTest.
	bool Ensure( GLsizei requestedWidth, GLsizei requestedHeight, GLint format );

	/// Make the buffer at least this big, growing it if it is not and never
	/// shrinking it. A buffer that grows keeps whichever is larger on each axis
	/// of what it had and what was asked for, so a lattice alternating between
	/// wide-and-short and narrow-and-tall settles rather than reallocating on
	/// every swap. Cleared when it is allocated, like Ensure().
	bool Reserve( GLsizei requestedWidth, GLsizei requestedHeight, GLint format );

	/// How many times this buffer has been (re)allocated. For the harness.
	unsigned int Allocations() const
	{
		return allocations;
	}

	/// Release everything, including the colour texture the SDK forgets.
	void Destroy();

	bool IsValid() const
	{
		return GetGLID() != 0;
	}

private:
	/// Release whatever is there and allocate afresh at exactly this size,
	/// cleared, with the caller's texture binding preserved.
	bool allocate( GLsizei requestedWidth, GLsizei requestedHeight, GLint format );

	unsigned int allocations = 0;

	/// FFGLFBO::Initialise() less the depth renderbuffer: the framebuffer, the
	/// colour texture and its attachment, and everything released again if
	/// the framebuffer is not complete.
	bool InitialiseColourOnly( GLsizei requestedWidth, GLsizei requestedHeight, GLint format );
};

} // namespace macroblock
