#pragma once

#include "star_terrain/io/TerrainLibrary.hpp"

#include <star_common/Handle.hpp>

#include <exception>
#include <filesystem>
#include <future>
#include <optional>
#include <string>
#include <utility>

namespace star::terrain::service
{
/// @brief Resolved terrain library entry: its metadata plus the loaded library or read failure.
struct TerrainLibraryRecord
{
    star::Handle handle{};
    std::string displayName;
    std::filesystem::path terrainRootPath;
    std::optional<TerrainLibrary> library;
    std::optional<std::string> error;

    [[nodiscard]] const std::string &getDisplayName() const noexcept
    {
        return displayName;
    }
};

/// @brief Pending terrain library entry: owns the entry metadata and the in-flight per-entry read.
/// @details real() consumes the read and produces the resolved TerrainLibraryRecord, folding read failures into the
/// record's error string.
class PendingTerrainLibrary
{
  public:
    PendingTerrainLibrary(std::string displayName, std::filesystem::path terrainRootPath,
                          std::future<TerrainLibrary> future)
        : m_displayName(std::move(displayName)), m_terrainRootPath(std::move(terrainRootPath)),
          m_future(std::move(future))
    {
    }
    PendingTerrainLibrary(const PendingTerrainLibrary &) = delete;
    PendingTerrainLibrary &operator=(const PendingTerrainLibrary &) = delete;
    PendingTerrainLibrary(PendingTerrainLibrary &&) noexcept = default;
    PendingTerrainLibrary &operator=(PendingTerrainLibrary &&) noexcept = default;
    ~PendingTerrainLibrary() = default;

    star::Handle handle{};

    [[nodiscard]] const std::string &getDisplayName() const noexcept
    {
        return m_displayName;
    }

    [[nodiscard]] TerrainLibraryRecord real()
    {
        TerrainLibraryRecord record{.displayName = std::move(m_displayName),
                                    .terrainRootPath = std::move(m_terrainRootPath)};
        record.handle = handle;
        try
        {
            record.library = m_future.get();
        }
        catch (const std::exception &e)
        {
            record.error = e.what();
        }
        catch (...)
        {
            record.error = "Unknown terrain library read failure";
        }
        return record;
    }

  private:
    std::string m_displayName;
    std::filesystem::path m_terrainRootPath;
    std::future<TerrainLibrary> m_future;
};
} // namespace star::terrain::service
