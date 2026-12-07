#include "computers/server/disk_image.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

#include <devices/media.hpp>

namespace trillek::computers {

namespace {

// Where the write-protect byte is in a VCD file's header: after the magic "VCD", the version and the disk type.
constexpr std::streamoff kWriteProtectOffset = 5;

constexpr computer::DiskDescriptor kDescriptor{
	.TypeDisk = computer::DiskType::FLOPPY,
	// Clear while the sectors are written: the library refuses a write to a protected disk. Set in the file after.
	.writeProtect = false,
	.NumSides = 2,
	.TracksPerSide = 40,
	.SectorsPerTrack = kDiskSectorsPerTrack,
	.BytesPerSector = kDiskSectorBytes,
};

std::expected<void, std::string>
WriteSectors(const std::vector<std::uint8_t>& bytes, const std::filesystem::path& image) {
	computer::Media media(image.string(), kDescriptor);
	if (!media.isValid()) {
		return std::unexpected(std::format("can't create the disk image '{}'", image.string()));
	}
	std::array<std::uint8_t, kDiskSectorBytes> sector{};
	for (std::size_t first = 0, n = 0; first < bytes.size(); first += kDiskSectorBytes, ++n) {
		sector.fill(0);
		const std::size_t count = std::min(kDiskSectorBytes, bytes.size() - first);
		std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(first), count, sector.begin());
		// The library's LBA of Disk sector n: a track's 8 LBAs hold its 7 usable sectors.
		const std::size_t track = n / kDiskUsableSectorsPerTrack;
		const std::size_t where = track * kDiskSectorsPerTrack + n % kDiskUsableSectorsPerTrack;
		const auto lba = static_cast<std::uint16_t>(where);
		if (media.writeSector(lba, sector.data(), sector.size()) != computer::ERRORS::NONE) {
			return std::unexpected(std::format("can't write sector {} of '{}'", n, image.string()));
		}
	}
	return {};
}

} // namespace

std::expected<void, std::string>
WriteDiskImage(const std::filesystem::path& binary, const std::filesystem::path& image) {
	std::ifstream in(binary, std::ios::binary);
	if (!in) {
		return std::unexpected(std::format("can't read '{}'", binary.string()));
	}
	const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
	if (bytes.size() > kDiskBytes) {
		return std::unexpected(
			std::format("'{}' is {} bytes, more than the {} a Disk holds", binary.string(), bytes.size(), kDiskBytes)
		);
	}
	std::error_code ignored;
	std::filesystem::create_directories(image.parent_path(), ignored);
	if (auto written = WriteSectors(bytes, image); !written) {
		return written;
	}
	std::fstream header(image, std::ios::in | std::ios::out | std::ios::binary);
	header.seekp(kWriteProtectOffset);
	header.put(1);
	header.flush();
	if (!header) {
		return std::unexpected(std::format("can't write-protect '{}'", image.string()));
	}
	return {};
}

} // namespace trillek::computers
