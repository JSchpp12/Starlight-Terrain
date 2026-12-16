#pragma once

#include "star_terrain/command/GetAllTerrainLibraryRegistrations.hpp"
#include "star_terrain/command/GetLibraryCartForTerrain.hpp"
#include "star_terrain/io/TerrainLibraryReader.hpp"
#include "star_terrain/service/PendingTerrainLibrary.hpp"

#include <star_common/Handle.hpp>
#include <starlight/policy/command/ListenFor.hpp>
#include <starlight/service/LibraryStore.hpp>

#include <cstdint>
#include <expected>
#include <filesystem>
#include <future>
#include <optional>
#include <string>

namespace star::core
{
class CommandBus;
class WorkerPool;
} // namespace star::core

namespace star::job
{
class TaskManager;
} // namespace star::job

namespace star::service
{
struct InitParameters;
} // namespace star::service

namespace star::terrain::service
{
template <typename T>
using ListenForGetAllTerrainLibraryRegistrations =
    star::policy::command::ListenFor<T, command::GetAllTerrainLibraryRegistrations,
                                     command::get_all_terrain_library_registrations::GetTypeName,
                                     &T::onGetAllTerrainLibraryRegistrations>;

template <typename T>
using ListenForGetLibraryCartForTerrain =
    star::policy::command::ListenFor<T, command::GetLibraryCartForTerrain,
                                     command::get_library_cart_for_terrain::GetTypeName,
                                     &T::onGetLibraryCartForTerrain>;

/// @brief Owns the terrain library scan and every entry's library record.
class TerrainFileService
{
  public:
    /// @param configuredTerrainDir The terrain directory from the app config. The library root is derived from its
    /// parent directory.
    explicit TerrainFileService(std::string configuredTerrainDir);
    TerrainFileService(const TerrainFileService &) = delete;
    TerrainFileService &operator=(const TerrainFileService &) = delete;
    TerrainFileService(TerrainFileService &&other);
    TerrainFileService &operator=(TerrainFileService &&other);
    ~TerrainFileService() = default;

    void setInitParameters(star::service::InitParameters &params);

    void negotiateWorkers(star::core::WorkerPool &, star::job::TaskManager &)
    {
    }

    void init();

    void shutdown();

    void onGetAllTerrainLibraryRegistrations(command::GetAllTerrainLibraryRegistrations &cmd);
    void onGetLibraryCartForTerrain(command::GetLibraryCartForTerrain &cmd);

  private:
    using TerrainStore = star::service::LibraryStore<TerrainLibraryRecord, PendingTerrainLibrary>;

    void ensureLibraryBuilt();
    void addEntry(std::string displayName, std::filesystem::path terrainRootPath);
    std::expected<const TerrainLibrary *, std::string> resolveEntry(star::Handle handle);
    void initListeners(star::core::CommandBus &bus);
    void cleanupListeners(star::core::CommandBus &bus);

    std::string m_configuredTerrainDir;
    std::future<TerrainLibraryScanResult> m_libraryFuture;
    /// @brief Stable entry storage. Each entry starts pending and swaps to its record on resolve; entries are only
    /// ever added during the initial scan, in sorted order.
    TerrainStore m_store;
    std::optional<std::string> m_scanError;
    bool m_libraryBuilt{false};
    star::core::CommandBus *m_cmd{nullptr};
    ListenForGetAllTerrainLibraryRegistrations<TerrainFileService> m_onGetAll;
    ListenForGetLibraryCartForTerrain<TerrainFileService> m_onGetCart;
};
} // namespace star::terrain::service
