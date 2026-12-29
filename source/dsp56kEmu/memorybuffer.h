#pragma once

#include <vector>

#include "dsp56kBase/mmuhelper.h"
#include "types.h"

namespace dsp56k
{
	// A range of DSP addresses below the external memory address that shows external memory, in P, X and Y alike. On
	// the chip, that is a chip select window over memory that decodes fewer address lines than the DSP drives
	struct MemoryMirror
	{
		TWord address;	// first DSP address of the mirror
		TWord size;		// number of words
		TWord source;	// DSP address of the external memory word that appears at 'address'
	};

#ifdef __ANDROID__
	class MemoryBuffer
	{
	public:
		MemoryBuffer(TWord _pSize, TWord _xySize, TWord _externalMemAddress, const std::vector<MemoryMirror>& _mirrors, const void* _near = nullptr) {}
		~MemoryBuffer() {}

		bool isValid() const { return false; }
		bool isWrapped() const { return false; }

		TWord* ptrX() const { return nullptr; }
		TWord* ptrY() const { return nullptr; }
		TWord* ptrP() const { return nullptr; }
	};
#else
	class MemoryBuffer
	{
	public:
		MemoryBuffer(TWord _pSize, TWord _xySize, TWord _externalMemAddress, const std::vector<MemoryMirror>& _mirrors, const void* _near = nullptr);
		~MemoryBuffer() = default;

		bool isValid() const { return m_isValid; }

		// All of the DSP address range is mapped, and what is above the memory shows the memory again
		bool isWrapped() const { return m_isWrapped; }

		TWord* ptrX() const { return m_x; }
		TWord* ptrY() const { return m_y; }
		TWord* ptrP() const { return m_p; }

	private:
		MmuHelper m_mmu;

		TWord* m_x = nullptr;
		TWord* m_y = nullptr;
		TWord* m_p = nullptr;

		bool m_isValid = false;
		bool m_isWrapped = false;
	};
#endif
}
