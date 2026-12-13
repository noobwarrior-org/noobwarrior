/*
 * Copyright (C) 2026 Hattozo
 *
 * This file is part of noobWarrior.
 *
 * noobWarrior is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * noobWarrior is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with noobWarrior; if not, see
 * <https://www.gnu.org/licenses/>.
 */
// === noobWarrior ===
// File: EmuDb.h
// Started by: Hattozo
// Started on: 2/17/2025
// Description: A high-level interface to access a specialized noobWarrior SQLite database that contains Roblox items and other data
/*
 * EmuDb File Format Documentation
 * ====== Purpose ======
 * The purpose of the EmuDb file format is to store items in a format
 * that is compatible with the Roblox web backend and game engine.
 * Additionally, it is also repurposed to be an all-in-one place for the
 * developer to store their works for a project.
 *
 * ====== Technical Overview ======
 * The EmuDb file format uses SQLite for its backend. All read/write
 * operations to the file are handled with SQL.
 *
 * Changes to the file format are made through constructing new SQL statements
 * in "migrations" and applying them in order when the file is opened.
 *
 * Its official file extension is ".nwdb" and it is intended to be used in
 * the noobWarrior software.
 *
 * Officially, developers should interface with the file using either the C++,
 * C, or Lua API's that we have created. Do not manually execute SQL statements
 * into the database if you want to guarantee stability.
 *
 * From the C++ abstraction side, all Roblox items are accessed through
 * repositories
 *
 * ====== Key SQL Tables ======
 * === Meta ===
 * This is where metadata about the database is stored.
 * It contains a few properties that can be changed by the user.
 * == Properties ===
 * (Title) This is, of course, the title.
 * (Description) What describes this database?
 * (Version) The version of the database. Please note that this is not the
 * version of the file format, but a set value by the author in order to
 * denote the version of the users project.
 * (Icon) A Base64 encoded string that contains a valid image file.
 * (Mutable) Allows the database to be modified by players during runtime. This is a policy flag,
 * not a file permission: the emulator refuses runtime writes when it is off (see
 * AllowsRuntimeWrites), and EmuDbManager opens such a database read-only when mounting it. The
 * project editor deliberately opens its own read-write connection, so turning this off never locks
 * you out of turning it back on.
 * (CompressionType) A boolean that corresponds to CompressionType enum.
 * If set with API, it will compress all binary blobs in the database using the
 * specified compression algorithm.
 * (OnlyEnableIfServerWithPlaceFromThisDatabaseIsRunning) Items from this
 * database will only be requested by the emulator if one of your running game
 * servers has loaded a place from this database.
 * (TakeHigherPriorityIfServerWithPlaceFromThisDatabaseIsRunning) Makes the
 * database have a higher priority if one of the running game servers has
 * loaded a place from this database. You can turn this on if you are
 * paranoid of conflicting ID's. WARNING: This prevents people from being able
 * to make asset replacement mods for your game.
 */

#pragma once
#include <NoobWarrior/SqlDb/SqlDb.h>
#include <NoobWarrior/SqlDb/Common.h>
#include <NoobWarrior/SqlDb/Statement.h>
#include <NoobWarrior/EmuDb/ItemType.h>
#include <NoobWarrior/EmuDb/ContentImages.h>
#include <NoobWarrior/EmuDb/Item/Asset.h>
#include <NoobWarrior/EmuDb/Item/Universe.h>
#include <NoobWarrior/EmuDb/Item/User.h>
#include <NoobWarrior/EmuDb/Item/Badge.h>

#include <NoobWarrior/Roblox/Api/Asset.h>
#include <NoobWarrior/Log.h>

#include <sqlite3.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include <cstdint>

#define NOOBWARRIOR_BEGIN_PROP_SETTER for (int i = 0; i < sqlite3_column_count(stmt); i++) {
#define NOOBWARRIOR_END_PROP_SETTER }
#define NOOBWARRIOR_SET_PROP_FIELD(field, tableFieldName, type) if (strncmp(sqlite3_column_name(stmt, i), tableFieldName, 4) == 0) { \
	auto var = sqlite3_column_##type(stmt, i); \
	field = var; \
    }

#define NOOBWARRIOR_BIND_FIELD()

namespace NoobWarrior {
// Identifies a body part in UserCharacterBodyColor.BodyPart. The order mirrors the Roblox avatar
// API's bodyColors fields. Shared by the backup writer and the local-player editor's importer so the
// stored colors round-trip.
enum class UserCharacterBodyPart {
    Head     = 0,
    Torso    = 1,
    RightArm = 2,
    LeftArm  = 3,
    RightLeg = 4,
    LeftLeg  = 5
};

struct SearchOptions {
    int Offset{0}; // Where do you want to start?
    int Limit{99}; // How much do you want to go up to?
    std::string Query{}; // Leave blank to make it search the entire database
    std::optional<int64_t> CreatorId{}; // Leave null to disable creator filter
    Roblox::CreatorType CreatorType{};
    Roblox::AssetType AssetType{Roblox::AssetType::None}; // Does not apply if you aren't searching for assets
};

/**
 * @brief A noobWarrior database that can contain Roblox assets, users, games, etc.
 */
class EmuDb : public SqlDb {
    friend class Statement;
public:
    enum class CompressionType {
        None,
        ZStandard
    };

    static std::vector<unsigned char> RetrieveAssetTypeImageData(Roblox::AssetType type);
    static bool IsZstdCompressed(const std::vector<unsigned char>& data);

    /**
     * @param autocommit Will enable SQLite's auto-commit feature if true; any writes you do to the database are immediately saved to disk. Set this to false if you are not using this in the context of a rapidly changing online database.
     * @param openMode Opening read-only guarantees the file on disk is never touched. Migrations
     * cannot run in that mode, so a read-only database whose schema is behind the current one fails
     * with FailReason::ReadOnlyOutOfDate rather than being silently upgraded.
     */
    EmuDb(const std::string &path = ":memory:", bool autocommit = true,
          OpenMode openMode = OpenMode::ReadWrite);

    /**
     * @brief Reads one Meta value straight out of a database file, without opening it as an EmuDb.
     *
     * Deliberately lighter than a real open: no migration, no FTS5 check, and a read-only connection,
     * so it works on a database this build would refuse to mount and never modifies the file. Callers
     * use it to describe a database they are not opening -- one a plugin is merely offering, or one
     * whose open mode has not been decided yet. Empty when the file or key cannot be read.
     */
    static std::string ProbeMetaValue(const std::filesystem::path &path, const std::string &key);

    /**
     * @brief The title a database calls itself, for listing one that is not open. Empty if it has none.
     */
    static std::string ProbeTitle(const std::filesystem::path &path);

    /**
     * @brief The icon a database carries, decoded, for listing one that is not open. Empty if it has none.
     */
    static std::vector<unsigned char> ProbeIcon(const std::filesystem::path &path);

    /**
     * @brief Reads the Mutable meta flag of a database file without holding it open, so a caller can
     * pick an open mode before opening it for real. Returns true (the permissive default) for
     * anything it cannot read.
     */
    static bool ProbeIsMutable(const std::filesystem::path &path);

    /**
     * @brief The 256x256 image a database gets as its icon when it has none of its own. Exposed
     * because a read-only database cannot be given one (writing is the whole thing it will not do),
     * so callers that display an icon have to supply the same default themselves.
     */
    static std::vector<unsigned char> GetDefaultIconData();

    int GetMigrationVersion();

    /**
     * @brief True when every migration this build knows about is already recorded in the file.
     * Used to decide whether a read-only database is safe to use, since it cannot be migrated.
     */
    bool IsSchemaUpToDate();

    SqlDb::Response SaveAs(const std::string &path);

    /**
     * @brief Commits the current SQLite transaction, which will write all changes to disk.
     */
    SqlDb::Response WriteChangesToDisk();

    /**
     * @brief Returns true if this database has unsaved changes.
     */
    bool IsDirty();
    void MarkDirty();
    void UnmarkDirty();

    std::string GetMigrationFailMsg();

    /**
     * @brief The Mutable meta flag: whether players are allowed to modify this database at runtime.
     * Absent or unparseable means mutable, so databases predating the flag keep working.
     */
    bool IsMutable();
    SqlDb::Response SetMutable(bool value);

    /**
     * @brief The single predicate emulator handlers should consult before writing to a database on a
     * player's behalf: false when the database is opened read-only or has Mutable turned off.
     */
    bool AllowsRuntimeWrites();

    /* Meta functions */
    std::string GetMetaKeyValue(const std::string &key);
    std::string GetTitle();
    std::string GetDescription();
    std::string GetVersion();
    std::string GetAuthor();
    std::vector<unsigned char> GetIcon();
    CompressionType GetCompressionType();

    SqlDb::Response SetMetaKeyValue(const std::string &key, const std::string &value);
    SqlDb::Response SetTitle(const std::string &title);
    SqlDb::Response SetDescription(const std::string &desc);
    SqlDb::Response SetVersion(const std::string &ver);
    SqlDb::Response SetAuthor(const std::string &author);
    SqlDb::Response SetIcon(const std::vector<unsigned char> &icon);

    /* Statistics & maintenance */

    /**
     * @brief How many rows of an item type this database holds.
     */
    int64_t CountItems(ItemType type);

    /**
     * @brief What the database costs, and how much of that is currently dead weight.
     *
     * Sizes come from SQLite's own page accounting rather than the file system, so they describe the
     * database rather than the file around it and stay meaningful for an in-memory one.
     */
    struct StorageStats {
        int64_t PageSize {0};
        int64_t PageCount {0};
        int64_t FreePages {0};   // on the freelist: allocated to the file, holding nothing
        int64_t BlobCount {0};   // rows in BlobStorage
        int64_t BlobBytes {0};   // what those rows weigh, which is the bulk of any content database

        int64_t TotalBytes() const { return PageSize * PageCount; }
        int64_t FreeBytes() const { return PageSize * FreePages; }
    };
    StorageStats GetStorageStats();

    enum class AutoVacuumMode {
        None = 0,
        Full = 1,
        Incremental = 2
    };
    AutoVacuumMode GetAutoVacuumMode();

    /**
     * @brief Switches the auto-vacuum mode.
     *
     * SQLite fixes this when the database is created, so changing it on a file that already has
     * content means rewriting the whole thing: this runs a Vacuum(), and everything said there about
     * committing first applies here too.
     */
    SqlDb::Response SetAutoVacuumMode(AutoVacuumMode mode);

    /**
     * @brief Rebuilds the database, reclaiming every free page and defragmenting what is left.
     *
     * VACUUM cannot run inside a transaction, and an EmuDb opened with autocommit off holds one for
     * its entire session, so this commits first. Pending edits therefore reach disk whether or not
     * the vacuum itself then succeeds, which anything offering this to a user has to say out loud.
     */
    SqlDb::Response Vacuum();

    /**
     * @brief Hands free pages back to the file system without rewriting the database.
     *
     * The cheap counterpart to Vacuum(), and the whole reason to turn Incremental auto-vacuum on.
     * In any other mode SQLite treats it as a no-op rather than an error, so this reports
     * DidNothing instead of pretending it shrank something.
     *
     * Commits first for the same reason Vacuum() does: pages released inside the session's
     * transaction do not leave the file until that transaction ends.
     * @param pages How many pages to release, or 0 for all of them.
     */
    SqlDb::Response TrimFreePages(int pages = 0);

    /**
     * @brief Runs SQLite's own consistency check across the database.
     * @param messageOutput Set to what SQLite reported: "ok", or the list of problems it found.
     */
    bool CheckIntegrity(std::string *messageOutput = nullptr);

    /**
     * @brief Deletes every blob that nothing references any more, returning how many it freed.
     *
     * Where GarbageCollectBlobIfOrphaned() checks a single hash against a fixed list of referencing
     * columns, this sweeps the whole table and finds those columns from the schema itself (every
     * foreign key pointing at BlobStorage) so it stays correct as later migrations add more.
     */
    int64_t GarbageCollectOrphanedBlobs();

    struct PreparedBlob {
        std::string Hash;
        std::vector<unsigned char> Stored;
    };
    // Hashes and compresses without touching the database, so it can run on any thread.
    static std::optional<PreparedBlob> PrepareBlob(const std::vector<unsigned char> &data, CompressionType compression);
    SqlDb::Response AddPreparedBlob(const PreparedBlob &blob);

    /* Generic item functions */
    SqlDb::Response AddBlob(const std::vector<unsigned char> &data, std::string *hashOutput = nullptr);
    SqlDb::Response AddBlob(const std::filesystem::path &path, std::string *hashOutput = nullptr);
    SqlDb::Response AddItem(ItemType type, SqlRow row);
    SqlDb::Response UpdateItem(ItemType type, int64_t id, SqlRow row);
    SqlDb::Response DeleteItem(ItemType type, int64_t id);
    bool DoesItemExist(ItemType type, int64_t id);
    
    // A deep, self-contained snapshot of a single item: its parent row, every dependent row that
    // the schema's foreign keys hang off it, and the raw content-addressed blobs those rows
    // reference. Produced by ExportItem and consumed by ImportItem to copy an item from one
    // database into another (the basis of the SDK's copy/cut/paste).
    struct ItemSnapshot {
        ItemType Type {};
        int64_t Id {0};
        struct TableData {
            std::string Table;
            SqlRows Rows;
        };
        std::vector<TableData> Tables;   // Tables[0] is always the parent item's table.
        // hash -> the exact bytes stored in BlobStorage. Kept in their stored (possibly
        // zstd-compressed) form; the hash still identifies the uncompressed data, so a copied
        // blob stays valid and resolvable in any target database regardless of its compression.
        std::vector<std::pair<std::string, std::vector<unsigned char>>> Blobs;
    };

    // Reads a complete, transferable copy of an item (its row, dependent rows, and blobs) into
    // `out`. Returns NotFound if the item isn't in this database.
    SqlDb::Response ExportItem(ItemType type, int64_t id, ItemSnapshot *out);

    // Writes a previously exported item into this database. If an item with the same id already
    // exists: overwrite=true replaces it (delete-then-insert), overwrite=false writes nothing and
    // returns ConstraintViolation. The whole import runs inside a savepoint, so a failure leaves
    // the database untouched.
    SqlDb::Response ImportItem(const ItemSnapshot &snapshot, bool overwrite);

    // Rewrites every reference to the snapshot's current id (the parent row's Id column and each
    // dependent row's foreign-key column that points at the parent table) to newId, so the snapshot
    // can be imported under a different id. The referencing columns are discovered from the live
    // schema. Does nothing on an empty snapshot or when newId equals the current id.
    void ReassignSnapshotId(ItemSnapshot &snapshot, int64_t newId);

    /* Asset functions */
    SqlDb::Response AttachDataToAsset(int64_t id, int version, const std::vector<unsigned char> &data);
    SqlDb::Response DetachDataFromAsset(int64_t id, int version);

    SqlDb::Response AttachBlobHashToAsset(int64_t id, int version, const std::string &hash);
    SqlDb::Response DetachBlobHashFromAsset(int64_t id, int version, const std::string &hash);

    // Stores an externally-rendered thumbnail (e.g. fetched from Roblox) as the asset's
    // autogenerated thumbnail, attached to its latest data version. Used by AssetEnricher so
    // grabbed assets show a preview in the SDK without polluting the item list with fake images.
    SqlDb::Response AttachThumbnailDataToAsset(int64_t id, const std::vector<unsigned char> &data);

    SqlDb::Response AttachHistoricalDataToAsset(int64_t id, SqlRow row);
    SqlDb::Response DetachHistoricalDataFromAsset(int64_t id, SqlRow row);

    SqlDb::Response AttachMicrotransactionDataToAsset(int64_t id, SqlRow row);
    SqlDb::Response DetachMicrotransactionDataFromAsset(int64_t id, SqlRow row);

    SqlDb::Response AddThumbnailToPlace(int64_t id, int64_t imageId);
    SqlDb::Response RemoveThumbnailFromPlace(int64_t id, int64_t imageId);

    // Stores Roblox's default *placeholder* carousel render (the wide GameMediaItem image a game with
    // no thumbnails of its own is served) for a place. It has no backing Image asset, so the bytes
    // live in AssetPlaceThumbnail.AutogeneratedThumbnailHash instead of as a real Image asset.
    SqlDb::Response AddPlaceholderThumbnailToPlace(int64_t id, const std::vector<unsigned char> &data);

    // Loads a BlobStorage blob by hash and returns it ready to display: un-zstd'd (storage compression)
    // and un-gzip'd (some Roblox asset bodies). Empty vector if the hash is blank/absent/undecodable.
    std::vector<unsigned char> DecodeImageBlob(const std::string &hash);

    // Renders the asset with the place/avatar renderer and stores the result as its autogenerated
    // thumbnail (plus the wide carousel image for a place). Needs a renderer installed through
    // SetThumbnailRenderer, which Core does; without one it fails.
    SqlDb::Response RenderThumbnailForAsset(int64_t id, int version = 0);

    // Whether the asset has a picture of its own: an image, an autogenerated thumbnail, or (for a
    // place) a carousel image.
    bool HasThumbnail(int64_t id);

    // Called after data is attached to an asset, on the thread that attached it. Core uses it to
    // render thumbnails for new places and models. Process-wide.
    static void SetAssetDataAttachedHook(std::function<void(EmuDb *, int64_t)> hook);
    static void SetThumbnailRenderer(std::function<SqlDb::Response(EmuDb *, int64_t)> renderer);

    // Expires when this database closes, so deferred work can tell whether it may still use it.
    std::weak_ptr<void> GetLifetimeToken() const { return mLifetime; }

    // Resolves the SHA-256 BlobStorage key without loading or decompressing the blob itself.
    // Version zero selects the latest available version, matching RetrieveAssetData.
    SqlDb::Response RetrieveAssetDataHash(int64_t id, int version, std::string *hashOutput);
    SqlDb::Response RetrieveAssetData(int64_t id, int version, std::vector<unsigned char> *dataOutput, std::string *hashOutput = nullptr);

    // Like RetrieveAssetData, but additionally un-gzips the body when it's gzip-encoded (some Roblox
    // asset bodies, e.g. audio/video pulled from assetdelivery, are stored gzipped). Returns data
    // ready to hand to a decoder or media player.
    SqlDb::Response RetrieveDecodedAssetData(int64_t id, int version, std::vector<unsigned char> *dataOutput, std::string *hashOutput = nullptr);

    /* Universe/place functions */

    // Links/unlinks a place to a universe through the UniversePlace junction table. AddPlaceToUniverse
    // is idempotent (re-adding the same pair is a no-op).
    SqlDb::Response AddPlaceToUniverse(int64_t universeId, int64_t placeId);
    SqlDb::Response RemovePlaceFromUniverse(int64_t universeId, int64_t placeId);

    // Resolves the universe a place belongs to. A place is linked to a universe either explicitly
    // (the UniversePlace junction table) or by being that universe's start place (Universe.StartPlaceId).
    // Returns std::nullopt if neither link exists in this database.
    std::optional<int64_t> GetUniverseIdForPlace(int64_t placeId);

    // Returns a universe's start (root) place id, or std::nullopt if the universe isn't in this
    // database or has no start place set.
    std::optional<int64_t> GetStartPlaceIdForUniverse(int64_t universeId);

    // Returns a universe's avatar type (a Roblox::UniverseAvatarType value stored in UniverseMisc),
    // or std::nullopt if the universe has no UniverseMisc row / the column is unset in this database.
    std::optional<int> GetUniverseAvatarType(int64_t universeId);

    // Returns the experience-level voice opt-in stored in UniverseMisc. A known
    // universe without a misc row retains the legacy enabled default; unknown
    // universe ids return std::nullopt.
    std::optional<bool> GetUniverseVoiceChatEnabled(int64_t universeId);

    // The columns the develop "search/universes" homepage list needs to describe one universe.
    struct UniverseSummary {
        int64_t Id {0};
        std::string Name;
        std::optional<int64_t> StartPlaceId;
        std::optional<int64_t> UserId;
        std::optional<int64_t> GroupId;
        int64_t Created {0};          // unix epoch seconds (0 if unset)
        int64_t Updated {0};          // unix epoch seconds (0 if unset)
        bool Active {true};
    };

    // Ids of universes stored in this database, newest (by Created) first. groupOwned selects between
    // user-owned universes (GroupId NULL -> develop "creator:User") and group-owned ones (GroupId set
    // -> "creator:Team"). limit <= 0 falls back to a sane default.
    std::vector<int64_t> ListUniverseIds(bool groupOwned, int limit, int offset);

    // Reads the descriptive columns of a single universe, or std::nullopt when it isn't in this database.
    std::optional<UniverseSummary> GetUniverseSummary(int64_t id);

    // Ids of every place belonging to a universe, its start place first. A universe's other places
    // live in the UniversePlace junction table, which does not necessarily list the start place, so
    // StartPlaceId is prepended separately and duplicates are dropped.
    std::vector<int64_t> ListUniversePlaceIds(int64_t universeId);

    // Returns the Name column of an item, or std::nullopt when the row is absent or its name is NULL.
    std::optional<std::string> GetItemName(ItemType type, int64_t id);

    // Returns the owning user's id for an item that has a UserId column (Asset, Universe, ...), or
    // std::nullopt when the row is absent or unowned by a user.
    std::optional<int64_t> GetCreatorUserId(ItemType type, int64_t id);

    // The columns the toolbox/marketplace endpoints need to describe a single asset.
    struct AssetSummary {
        int64_t Id {0};
        std::string Name;
        std::string Description;
        int Type {0};                 // Roblox::AssetType value (also the API "typeId")
        std::optional<int64_t> UserId;
        std::optional<int64_t> GroupId;
        int64_t Created {0};          // unix epoch seconds (0 if unset)
        int64_t Updated {0};          // unix epoch seconds (0 if unset)
    };

    // Returns the ids of assets matching a toolbox-style query: an optional asset type
    // (Roblox::AssetType::None matches any) and an optional name keyword (substring match), newest
    // first. limit <= 0 falls back to a sane default.
    std::vector<int64_t> SearchAssetIds(Roblox::AssetType type, const std::string &keyword, int limit, int offset);

    // Reads the descriptive columns of a single asset, or std::nullopt when it isn't in this database.
    std::optional<AssetSummary> GetAssetSummary(int64_t id);

    // The persisted fields returned by MarketplaceService:GetProductInfo for an asset. The nested
    // summary holds its identity/creator fields; the remaining values come from Asset and its
    // historical/microtransaction rows.
    struct AssetProductInfo {
        AssetSummary Summary;
        int64_t ImageId {0};
        bool Public {false};
        bool IsNew {false};
        int64_t Sales {0};
        std::optional<int> CurrencyType;
        std::optional<int64_t> Price;
        int LimitedType {0};
        std::optional<int64_t> Remaining;
        int MinimumMembershipLevel {0};
        int ContentRatingTypeId {0};
    };

    // Reads the complete local product-info view of an asset, or std::nullopt when it is absent.
    std::optional<AssetProductInfo> GetAssetProductInfo(int64_t id);

    /* Bundle functions */
    SqlDb::Response AddAssetToBundle(int64_t bundleId, int64_t assetId);
    SqlDb::Response RemoveAssetFromBundle(int64_t bundleId, int64_t assetId);

    SqlDb::Response AddAssetToOutfit(int64_t outfitId, int64_t assetId);
    SqlDb::Response RemoveAssetFromOutfit(int64_t outfitId, int64_t assetId);

    /* User functions */
    SqlDb::Response AddAssetToUserCharacter(int64_t userId, int64_t assetId);
    SqlDb::Response RemoveAssetFromUserCharacter(int64_t userId, int64_t assetId);

    // Upserts one of a user character's body-part colors into UserCharacterBodyColor. bodyPart is a
    // UserCharacterBodyPart value; color3 is a packed 0xRRGGBB integer.
    SqlDb::Response SetUserCharacterBodyColor(int64_t userId, int bodyPart, int color3);

    // Stores a user's avatar headshot image (fetched from Roblox) as User.HeadshotThumbnailHash so the
    // SDK can preview the user. Upserts the blob.
    SqlDb::Response AttachHeadshotToUser(int64_t userId, const std::vector<unsigned char> &data);

    // Stores a user's full-body avatar render in User.BustThumbnailHash (the body-image slot). Upserts.
    SqlDb::Response AttachBodyShotToUser(int64_t userId, const std::vector<unsigned char> &data);

    // Sets the picture a user uploaded for themselves (User.ProfilePictureHash), or clears it when data
    // is empty. The old picture's blob is collected if nothing else uses it.
    SqlDb::Response SetUserProfilePicture(int64_t userId, const std::vector<unsigned char> &data);
    std::vector<unsigned char> RetrieveUserProfilePicture(int64_t userId);

    std::vector<unsigned char> RetrieveImageData(NoobWarrior::ItemType itemType, int64_t id);
    std::vector<unsigned char> RetrieveUserHeadshotData(int64_t userId);

    // Returns the first real 768x432 carousel thumbnail linked to a place, falling back to Roblox's
    // stored wide default render. Unlike RetrieveImageData(Asset, placeId), this never follows the
    // place's square IconImageAssetId.
    std::vector<unsigned char> RetrievePlaceThumbnailData(int64_t placeId);

    template<typename T>
    static T GetValueFromColumnIndex(sqlite3_stmt *stmt, int columnIndex) {
        if constexpr (std::is_same_v<T, int> || std::is_same_v<T, bool>)
            return sqlite3_column_int(stmt, columnIndex);
        if constexpr (std::is_same_v<T, int64_t>)
            return sqlite3_column_int64(stmt, columnIndex);
        if constexpr (std::is_same_v<T, std::string>) {
            return std::string(reinterpret_cast<const char *>(sqlite3_column_text(stmt, columnIndex)));
        }
        if constexpr (std::is_same_v<T, std::vector<unsigned char>>) {
            std::vector<unsigned char> data;
            auto *buf = static_cast<unsigned char*>(const_cast<void*>(sqlite3_column_blob(stmt, columnIndex)));
            data.assign(buf, buf + sqlite3_column_bytes(stmt, columnIndex));
            return data;
        }
        T def {};
        return def;
    }

    // TODO: Optimize this so that it caches the results instead of having to go through the for loop everytime.
    template<typename T>
    static T GetValueFromColumnName(sqlite3_stmt *stmt, const std::string &columnName) {
        for (int i = 0; i < sqlite3_column_count(stmt); i++) {
            if (strncmp(sqlite3_column_name(stmt, i), columnName.c_str(), strlen(columnName.c_str())) == 0) {
                return GetValueFromColumnIndex<T>(stmt, i);
            }
        }
        T def {};
        return def;
    }

    static inline int GetTypeFromColumnName(sqlite3_stmt *stmt, const std::string &columnName) {
        for (int i = 0; i < sqlite3_column_count(stmt); i++) {
            if (strncmp(sqlite3_column_name(stmt, i), columnName.c_str(), strlen(columnName.c_str())) == 0) {
                return sqlite3_column_type(stmt, i);
            }
        }
        return 0;
    }

    static inline int GetBlobSizeFromColumnName(sqlite3_stmt *stmt, const std::string &columnName) {
        for (int i = 0; i < sqlite3_column_count(stmt); i++) {
            if (strncmp(sqlite3_column_name(stmt, i), columnName.c_str(), strlen(columnName.c_str())) == 0) {
                return sqlite3_column_bytes(stmt, i);
            }
        }
        return 0;
    }
protected:
    inline sqlite3_stmt* ConstructIdRecordStmtFromName(const std::string name, const int64_t id, const std::optional<int> &snapshot) {
        std::string stmtStr = std::format("SELECT * FROM {} WHERE Id = ? {};", name, snapshot.has_value() ? "AND Snapshot = ?" : "ORDER BY Snapshot DESC LIMIT 1");

        sqlite3_stmt *stmt;
        sqlite3_prepare_v2(mDb, stmtStr.c_str(), -1, &stmt, nullptr);
        sqlite3_bind_int64(stmt, 1, id);
        if (snapshot.has_value())
            sqlite3_bind_int(stmt, 2, snapshot.value());

        return stmt;
    }

    std::vector<unsigned char> RetrieveBlobFromTableName(int64_t id, const std::string &tableName, const std::string &columnName);
private:
    std::shared_ptr<void> mLifetime {std::make_shared<int>(0)};
    SqlDb::Response AttachBlobHashToAssetUnhooked(int64_t id, int version, const std::string &hash);

    bool VerifyIntegrityOfMigration();
    bool MigrateToLatestVersion();

    // Shared helpers for the asset auxiliary/junction tables. Each builds and runs a single
    // prepared statement; column names come from code (the same trusted-input assumption as
    // AddItem/UpdateItem), never from end users.
    // Inserts a raw, generic row into an arbitrary table (used by ImportItem). Columns the live
    // table doesn't have are skipped, mirroring AddItem's schema-drift tolerance. Returns false on
    // a prepare/step failure.
    bool InsertRawRow(const std::string &table, const SqlRow &row, const std::set<std::string> &existingColumns);

    SqlDb::Response UpsertAuxAssetRow(const std::string &table, int64_t id, const SqlRow &row);
    SqlDb::Response DetachAuxAssetRow(const std::string &table, int64_t id, const SqlRow &row);
    SqlDb::Response AddAssetLink(const std::string &table, int64_t ownerId, int64_t assetId);
    SqlDb::Response RemoveAssetLink(const std::string &table, int64_t ownerId, int64_t assetId);

    // Drops a content-addressed blob only when no table still references its hash.
    void GarbageCollectBlobIfOrphaned(const std::string &hash);

    // Names of every user table in the database (excludes SQLite's internal sqlite_* tables).
    std::vector<std::string> GetTableNames();

    // Column names that actually exist in `table` (read from the live schema). Lets AddItem/UpdateItem
    // tolerate schema drift: a column a newer build expects but an older database file never got is
    // skipped instead of failing the whole statement.
    std::set<std::string> GetColumnNames(const std::string &table);

    // Columns of `table` whose declared foreign key points at BlobStorage(Hash). Discovered from
    // the live schema via PRAGMA foreign_key_list, so it stays correct as migrations add tables.
    std::vector<std::string> GetBlobHashColumns(const std::string &table);

    // Inserts into `out` the (non-null, non-empty) blob hashes held by the BlobStorage-referencing
    // columns of every row in `table` where `whereColumn` = id. Used to remember which blobs a
    // cascading delete might orphan, before the rows holding those hashes are removed.
    void CollectRowBlobHashes(const std::string &table, const std::string &whereColumn, int64_t id,
                              std::set<std::string> &out);

    std::filesystem::path mPath;
    bool mAutoCommit;
    bool mDirty;

    std::string mMigrationFailMsg;
};
}
