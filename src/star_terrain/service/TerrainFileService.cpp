#include "star_terrain/service/TerrainFileService.hpp"

#include "star_terrain/io/LibraryCartReader.hpp"
#include "star_terrain/io/PendingLibraryCart.hpp"
#include "star_terrain/io/TerrainLibraryEntryReader.hpp"

#include <star_common/HandleTypeRegistry.hpp>
#include <starlight/command/FileIO/ReadFromFile.hpp>
#include <starlight/core/CommandBus.hpp>
#include <starlight/job/tasks/IOTask.hpp>
#include <starlight/service/InitParameters.hpp>

#include <cassert>
#include <exception>
#include <utility>

namespace star::terrain::service
{
static std::uint16_t TerrainLibraryHandleType()
{
    static const std::uint16_t type = star::common::HandleTypeRegistry::instance().registerType("stTerrainLibrary");
    return type;
}

TerrainFileService::TerrainFileService(std::string configuredTerrainDir)
    : m_configuredTerrainDir(std::move(configuredTerrainDir)), m_store(TerrainLibraryHandleType()), m_onGetAll(*this),
      m_onGetCart(*this)
{
}

TerrainFileService::TerrainFileService(TerrainFileService &&other)
    : m_configuredTerrainDir(std::move(other.m_configuredTerrainDir)),
      m_libraryFuture(std::move(other.m_libraryFuture)), m_store(std::move(other.m_store)),
      m_scanError(std::move(other.m_scanError)), m_libraryBuilt(other.m_libraryBuilt), m_cmd(other.m_cmd),
      m_onGetAll(*this), m_onGetCart(*this)
{
    other.m_cmd = nullptr;

    if (m_cmd != nullptr)
    {
        other.cleanupListeners(*m_cmd);
        initListeners(*m_cmd);
    }
}

TerrainFileService &TerrainFileService::operator=(TerrainFileService &&other)
{
    if (this == &other)
        return *this;

    if (m_cmd != nullptr)
        cleanupListeners(*m_cmd);

    m_configuredTerrainDir = std::move(other.m_configuredTerrainDir);
    m_libraryFuture = std::move(other.m_libraryFuture);
    m_store = std::move(other.m_store);
    m_scanError = std::move(other.m_scanError);
    m_libraryBuilt = other.m_libraryBuilt;
    m_cmd = other.m_cmd;

    other.m_cmd = nullptr;

    if (m_cmd != nullptr)
    {
        other.cleanupListeners(*m_cmd);
        initListeners(*m_cmd);
    }

    return *this;
}

void TerrainFileService::setInitParameters(star::service::InitParameters &params)
{
    m_cmd = &params.commandBus;
}

void TerrainFileService::init()
{
    assert(m_cmd != nullptr && "TerrainFileService requires a command bus");

    initListeners(*m_cmd);

    auto terrainRoot = std::filesystem::path{m_configuredTerrainDir}.parent_path();
    if (terrainRoot.empty())
        terrainRoot = "terrains";

    TerrainLibraryReader reader;
    m_libraryFuture = reader.getFuture();

    auto payload = star::job::tasks::io::ReadPayload<TerrainLibraryReader>{
        .filePath = std::move(terrainRoot), .readFunction = std::move(reader), .kind = star::io::PathKind::directory};
    auto task = star::job::tasks::io::CreateReadTask(std::move(payload));
    star::command::file_io::ReadFromFile command{std::move(task)};
    m_cmd->submit(command);
}

void TerrainFileService::shutdown()
{
    if (m_cmd != nullptr)
        cleanupListeners(*m_cmd);
}

void TerrainFileService::initListeners(star::core::CommandBus &bus)
{
    m_onGetAll.init(bus);
    m_onGetCart.init(bus);
}

void TerrainFileService::cleanupListeners(star::core::CommandBus &bus)
{
    m_onGetAll.cleanup(bus);
    m_onGetCart.cleanup(bus);
}

void TerrainFileService::ensureLibraryBuilt()
{
    if (m_libraryBuilt)
        return;

    m_libraryBuilt = true;

    if (m_cmd == nullptr)
    {
        m_scanError = "TerrainFileService is not initialized";
        return;
    }

    std::optional<TerrainLibraryScanResult> scan;
    try
    {
        scan = m_libraryFuture.get();
    }
    catch (const std::exception &e)
    {
        m_scanError = e.what();
        return;
    }
    catch (...)
    {
        m_scanError = "unknown terrain library scan failure";
        return;
    }

    if (!scan.has_value() || !scan->has_value())
    {
        m_scanError = scan.has_value() ? scan->error() : std::string{"unknown terrain library scan failure"};
        return;
    }

    // The scan reader already sorted the entries on the IO worker; handles are their positions in that order.
    auto entries = std::move(scan->value());
    m_store.reserve(entries.size());
    for (auto &entry : entries)
        addEntry(std::move(entry.displayName), std::move(entry.terrainRootPath));
}

void TerrainFileService::addEntry(std::string displayName, std::filesystem::path terrainRootPath)
{
    TerrainLibraryEntryReader reader;
    auto future = reader.getFuture();

    auto payload = star::job::tasks::io::ReadPayload<TerrainLibraryEntryReader>{
        .filePath = terrainRootPath, .readFunction = std::move(reader), .kind = star::io::PathKind::directory};
    auto task = star::job::tasks::io::CreateReadTask(std::move(payload));
    star::command::file_io::ReadFromFile command{std::move(task)};
    m_cmd->submit(command);

    m_store.add(PendingTerrainLibrary{std::move(displayName), std::move(terrainRootPath), std::move(future)});
}

std::expected<const TerrainLibrary *, std::string> TerrainFileService::resolveEntry(star::Handle handle)
{
    const auto *record = m_store.resolveHandle(handle);
    if (record == nullptr)
        return std::unexpected(std::string{"Unknown terrain library handle"});

    if (record->error.has_value())
        return std::unexpected(*record->error);
    if (!record->library.has_value())
        return std::unexpected(std::string{"Terrain library read result is no longer available"});

    return &*record->library;
}

void TerrainFileService::onGetAllTerrainLibraryRegistrations(command::GetAllTerrainLibraryRegistrations &cmd)
{
    try
    {
        ensureLibraryBuilt();

        command::GetAllTerrainLibraryRegistrationsReply reply;
        reply.scanError = m_scanError;

        reply.registrations.reserve(m_store.size());

        for (std::size_t i = 0; i < m_store.size(); ++i)
        {
            const auto &record = m_store.resolveAt(i);
            command::TerrainLibraryRegistration entry{
                .handle = record.handle, .displayName = record.displayName, .terrainRootPath = record.terrainRootPath};

            if (record.error.has_value())
                entry.error = *record.error;
            else if (record.library.has_value())
                entry.terrainShapeFile = record.library->terrainShapeFile;
            else
                entry.error = "Terrain library read result is no longer available";

            reply.registrations.push_back(std::move(entry));
        }

        cmd.getReply().set(std::move(reply));
    }
    catch (const std::exception &e)
    {
        cmd.getReply().set(command::GetAllTerrainLibraryRegistrationsReply{.registrations = {}, .scanError = e.what()});
    }
    catch (...)
    {
        cmd.getReply().set(command::GetAllTerrainLibraryRegistrationsReply{
            .registrations = {}, .scanError = "Unknown terrain registrations failure"});
    }
}

void TerrainFileService::onGetLibraryCartForTerrain(command::GetLibraryCartForTerrain &cmd)
{
    try
    {
        ensureLibraryBuilt();

        if (m_scanError.has_value())
        {
            cmd.getReply().set(
                command::GetLibraryCartForTerrainResult{std::unexpected(CartReadException{*m_scanError})});
            return;
        }

        auto library = resolveEntry(cmd.handle);
        if (!library)
        {
            cmd.getReply().set(
                command::GetLibraryCartForTerrainResult{std::unexpected(CartReadException{library.error()})});
            return;
        }

        LibraryCartReader reader{(*library)->terrainShapeFile, std::move(cmd.filters)};
        auto future = reader.getFuture();

        auto task = star::job::tasks::io::CreateReadTask(star::job::tasks::io::ReadPayload<LibraryCartReader>{
            .filePath = std::filesystem::path{(*library)->terrainRootPath},
            .readFunction = std::move(reader),
            .kind = star::io::PathKind::directory});
        star::command::file_io::ReadFromFile readCommand{std::move(task)};
        m_cmd->submit(readCommand);

        cmd.getReply().set(command::GetLibraryCartForTerrainResult{PendingLibraryCart{std::move(future)}});
    }
    catch (const std::exception &e)
    {
        cmd.getReply().set(command::GetLibraryCartForTerrainResult{std::unexpected(CartReadException{e.what()})});
    }
    catch (...)
    {
        cmd.getReply().set(
            command::GetLibraryCartForTerrainResult{std::unexpected(CartReadException{"Unknown terrain cart error"})});
    }
}
} // namespace star::terrain::service
