#pragma once

// A Nintendo 3DS game from its decrypted files: a cartridge dump (NCSD: .3ds, .cci), an installable title (CIA) or
// one program content (NCCH: .cxi, .app). The game is the NCCH of partition or content 0: its extended header (where
// the code goes, what the system lets it use), its ExeFS (.code, compressed or not) and its RomFS (the game's files).
// Encrypted content is refused: the console's keys are never used. The layouts: docs/runtime/3ds/containers.md.
#include "platform/platform.h"
#include <cstdint>
#include <string>
#include <vector>

namespace disc
{
    // The ExeFS .code's backward LZ, undone. False on a damaged buffer (nothing read or written out of bounds).
    bool CtrDecompressCode(const uint8_t* in, size_t size, std::vector<uint8_t>& out);

    class CtrTitle
    {
    public:
        struct Segment
        {
            uint32_t address = 0;
            uint32_t pages = 0; // 4 KiB pages it takes in memory
            uint32_t size = 0;  // bytes of it in .code
        };

        // The extended header's system control and access control parts that the host needs.
        struct Program
        {
            std::string title; // up to 8 characters
            Segment text, readOnly, data;
            uint32_t stackSize = 0;
            uint32_t bssSize = 0;
            bool compressedCode = false;
            uint64_t saveDataSize = 0;
            uint32_t kernelRelease = 0;        // 0x21D; 0 when the header gives none
            std::vector<std::string> services; // the services it may open, "fs:USER"
        };

        struct File
        {
            std::string path;    // "romfs/data/a.arc"; directories too, "romfs/data"
            uint64_t offset = 0; // in the file Open read
            uint64_t size = 0;
            bool directory = false;
        };

        CtrTitle() = default;
        CtrTitle(const CtrTitle&) = delete;
        CtrTitle& operator=(const CtrTitle&) = delete;
        ~CtrTitle();

        // False with `error` set: not a 3DS file, an encrypted one, or a damaged one.
        bool Open(const char* path, std::string& error);

        uint64_t ProgramId() const { return m_programId; }
        const std::string& ProductCode() const { return m_productCode; } // "CTR-P-ASPP"
        const Program& Info() const { return m_program; }
        const std::vector<File>& Files() const { return m_files; } // the RomFS, depth first

        // .code, decompressed when the header says so: text, read-only data and data, each from a page boundary.
        bool Code(std::vector<uint8_t>& out, std::string& error) const;
        // An ExeFS file as stored ("icon", "banner"); false when absent.
        bool ExeFsFile(const char* name, std::vector<uint8_t>& out) const;
        // The 0x400 bytes of the extended header's system and access control.
        bool ExtendedHeader(std::vector<uint8_t>& out) const;
        // From `offset` in the file Open read; false past its end.
        bool Read(uint64_t offset, void* out, uint64_t size) const;
        // The RomFS's file system (IVFC level 3) in the file, as a program reads it raw: 0 and 0 when there is none.
        uint64_t RomFsOffset() const { return m_romFsOffset; }
        uint64_t RomFsSize() const { return m_romFsSize; }

    private:
        struct ExeFsEntry
        {
            std::string name;
            uint64_t offset = 0; // in the file
            uint32_t size = 0;
        };

        PlatformFile m_file = InvalidPlatformFile;
        uint64_t m_fileSize = 0;
        uint64_t m_ncch = 0; // the game's NCCH, in the file
        uint64_t m_programId = 0;
        std::string m_productCode;
        Program m_program;
        std::vector<ExeFsEntry> m_exeFs;
        std::vector<File> m_files;
        uint64_t m_romFsOffset = 0, m_romFsSize = 0;

        bool FindNcch(std::string& error);
        bool ReadNcch(std::string& error);
        bool ReadExeFs(uint64_t offset, uint64_t size, std::string& error);
        bool ReadRomFs(uint64_t offset, uint64_t size, std::string& error);
    };
}
