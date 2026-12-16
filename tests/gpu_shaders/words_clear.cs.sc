// Words probe, first pass: zeroes the counter, word 0 of the GpuWords
// buffer at unit 0, so each frame's appends start from an empty list.

#include <bgfx_compute.sh>

BUFFER_RW(words, uint, 0);

NUM_THREADS(1, 1, 1)
void main()
{
	words[0] = 0u;
}
