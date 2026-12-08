#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <string>

namespace trillek::computers {

// The Disk every Drive reads: a floppy of 2 sides, 40 tracks of 8 sectors of 512 bytes, 320 KiB. The library's CHStoLBA
// refuses the 8th sector of a track (it checks `sector >= SectorsPerTrack` for a sector counted from 1), so only 7 of a
// track's sectors can be read or written, and a Disk holds 560 usable sectors.
inline constexpr std::size_t kDiskSectorsPerTrack = 8;
inline constexpr std::size_t kDiskUsableSectorsPerTrack = kDiskSectorsPerTrack - 1;
inline constexpr std::size_t kDiskSectorBytes = 512;
inline constexpr std::size_t kDiskSectors = 2 * 40 * kDiskUsableSectorsPerTrack;
inline constexpr std::size_t kDiskBytes = kDiskSectors * kDiskSectorBytes;

// Wraps the raw program binary at `binary` in a write-protected VCD working copy at `copy`, creating its directory and
// replacing a file already there, which nothing may hold open. The binary's bytes fill the Disk's usable sectors in
// order: sector n of the Disk (what a program reads, counting from 0) is sectors 1 to 7 of head 0 of track 0, then of
// head 1, then of head 0 of track 1, and so on. The last sector is padded with zeros and the rest zero. The error says
// why not: an unreadable binary, one larger than kDiskBytes, or a file that can't be written.
[[nodiscard]] std::expected<void, std::string>
WriteWorkingCopy(const std::filesystem::path& binary, const std::filesystem::path& copy);

} // namespace trillek::computers
