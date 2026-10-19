package org.noobwarrior.sdk

sealed interface FieldKind {
    data object Id : FieldKind
    data object SingleLineText : FieldKind
    data object MultiLineText : FieldKind
    data object WholeNumber : FieldKind
    data object Decimal : FieldKind
    data object Toggle : FieldKind
    data object Timestamp : FieldKind
    data class Reference(val type: ItemType) : FieldKind
    data class Choice(val options: List<ChoiceOption>) : FieldKind
}

data class ItemField(
    val column: String,
    val label: String,
    val kind: FieldKind,
    val required: Boolean = false,
)

data class FieldSection(val title: String, val fields: List<ItemField>)

object ItemFields {
    private val id = ItemField("Id", "Id", FieldKind.Id, required = true)
    private fun name(required: Boolean = false) = ItemField("Name", "Name", FieldKind.SingleLineText, required)
    private val image = ItemField("ImageId", "Image", FieldKind.Reference(ItemType.Asset))
    private val description = ItemField("Description", "Description", FieldKind.MultiLineText)
    private val created = ItemField("Created", "Created", FieldKind.Timestamp)
    private val updated = ItemField("Updated", "Updated", FieldKind.Timestamp)
    private val creatorUser = ItemField("UserId", "Creator user", FieldKind.Reference(ItemType.User))
    private val creatorGroup = ItemField("GroupId", "Creator group", FieldKind.Reference(ItemType.Group))
    private fun universe(required: Boolean) = ItemField("UniverseId", "Universe", FieldKind.Reference(ItemType.Universe), required)
    private val membership = ItemField("MinimumMembershipLevel", "Minimum membership", FieldKind.Choice(RobloxEnums.membershipType))
    private val contentRating = ItemField("ContentRatingTypeId", "Marked 13+", FieldKind.Toggle)

    private fun general(vararg fields: ItemField) = FieldSection("General", fields.toList())
    private fun details(vararg fields: ItemField) = FieldSection("Details", fields.toList())
    private fun section(title: String, vararg fields: ItemField) = FieldSection(title, fields.toList())

    private val handWritten: Map<ItemType, List<FieldSection>> = mapOf(
        ItemType.Asset to listOf(
            general(id, name(required = true), image),
            details(description, created, updated, creatorUser, creatorGroup),
            section(
                "Asset",
                ItemField("Type", "Type", FieldKind.Choice(RobloxEnums.assetType), required = true),
                ItemField("Public", "Public", FieldKind.Toggle),
                membership,
                contentRating,
            ),
        ),
        ItemType.Badge to listOf(
            general(id, name(required = true), image),
            details(description, created, updated, creatorUser, creatorGroup),
            section(
                "Badge",
                universe(required = true),
                ItemField("Enabled", "Enabled", FieldKind.Toggle),
                ItemField("Awarded", "Awarded", FieldKind.WholeNumber),
                ItemField("AwardedYesterday", "Awarded yesterday", FieldKind.WholeNumber),
            ),
        ),
        ItemType.Bundle to listOf(
            general(id, name(required = true)),
            details(description, created, updated, creatorUser, creatorGroup),
            section(
                "Bundle",
                ItemField("Type", "Type", FieldKind.Choice(RobloxEnums.bundleType), required = true),
                membership,
                contentRating,
            ),
            section(
                "Sales",
                ItemField("PriceInRobux", "Price (Robux)", FieldKind.WholeNumber),
                ItemField("IsForSale", "For sale", FieldKind.Toggle),
                ItemField("IsNew", "New", FieldKind.Toggle),
                ItemField("IsLimited", "Limited", FieldKind.Toggle),
                ItemField("IsLimitedUnique", "Limited unique", FieldKind.Toggle),
                ItemField("Remaining", "Remaining", FieldKind.WholeNumber),
                ItemField("Historical_Sales", "Sales", FieldKind.WholeNumber),
                ItemField("Historical_Favorites", "Favorites", FieldKind.WholeNumber),
            ),
        ),
        ItemType.DevProduct to listOf(
            general(id, name(required = true), image),
            details(description, created, updated),
            section(
                "Developer product",
                universe(required = true),
                ItemField("CurrencyType", "Currency", FieldKind.Choice(RobloxEnums.currencyType), required = true),
                ItemField("Price", "Price", FieldKind.WholeNumber, required = true),
            ),
        ),
        ItemType.Group to listOf(
            general(id, name(required = true), image),
            details(
                description,
                created,
                ItemField("OwnerId", "Owner", FieldKind.Reference(ItemType.User)),
            ),
            section(
                "Group",
                ItemField("Funds", "Funds", FieldKind.WholeNumber, required = true),
                ItemField("EnemyDeclarationsEnabled", "Enemy declarations", FieldKind.Toggle),
            ),
            section(
                "Shout",
                ItemField("Shout", "Shout", FieldKind.MultiLineText),
                ItemField("ShoutUserId", "Shouted by", FieldKind.Reference(ItemType.User)),
                ItemField("ShoutTimestamp", "Shouted on", FieldKind.Timestamp),
            ),
        ),
        ItemType.Outfit to listOf(
            general(id, name(required = true)),
            details(created, updated, ItemField("UserId", "Owner", FieldKind.Reference(ItemType.User))),
            section(
                "Body",
                ItemField("BodyType", "Body type", FieldKind.Choice(RobloxEnums.bodyType)),
                ItemField("Width", "Width", FieldKind.Decimal),
                ItemField("Height", "Height", FieldKind.Decimal),
                ItemField("Head", "Head", FieldKind.Decimal),
                ItemField("Proportions", "Proportions", FieldKind.Decimal),
            ),
        ),
        ItemType.Pass to listOf(
            general(id, name(required = true), image),
            details(description, created, updated, creatorUser, creatorGroup),
            section(
                "Pass",
                universe(required = true),
                ItemField("PriceInRobux", "Price (Robux)", FieldKind.WholeNumber, required = true),
                ItemField("IsForSale", "For sale", FieldKind.Toggle),
                ItemField("Historical_Likes", "Likes", FieldKind.WholeNumber),
                ItemField("Historical_Dislikes", "Dislikes", FieldKind.WholeNumber),
            ),
        ),
        ItemType.Set to listOf(
            general(id, name(required = true), image),
            details(description, created, updated, creatorUser, creatorGroup),
            section("Set", ItemField("Historical_Subscribers", "Subscribers", FieldKind.WholeNumber)),
        ),
        ItemType.Universe to listOf(
            general(id, name(required = true)),
            details(created, updated, creatorUser, creatorGroup),
            section(
                "Universe",
                ItemField("StartPlaceId", "Start place", FieldKind.Reference(ItemType.Asset)),
                ItemField("Active", "Active", FieldKind.Toggle),
                ItemField("Visits", "Visits", FieldKind.WholeNumber),
            ),
        ),
        ItemType.User to listOf(
            general(id, name(required = true), ItemField("DisplayName", "Display name", FieldKind.SingleLineText)),
            section(
                "Profile",
                ItemField("Status", "Status", FieldKind.SingleLineText),
                ItemField("Bio", "Bio", FieldKind.MultiLineText),
                ItemField("Email", "Email", FieldKind.SingleLineText),
                ItemField("Rank", "Rank", FieldKind.WholeNumber),
            ),
            section(
                "Activity",
                ItemField("JoinDate", "Joined", FieldKind.Timestamp),
                ItemField("LastOnline", "Last online", FieldKind.Timestamp),
                ItemField("PlaceVisits", "Place visits", FieldKind.WholeNumber),
                ItemField("Historical_FriendCount", "Friends", FieldKind.WholeNumber),
                ItemField("Historical_FollowersCount", "Followers", FieldKind.WholeNumber),
                ItemField("Historical_FollowingCount", "Following", FieldKind.WholeNumber),
            ),
            section(
                "Character",
                ItemField("CharacterBodyType", "Body type", FieldKind.Choice(RobloxEnums.bodyType)),
                ItemField("CharacterWidth", "Width", FieldKind.Decimal),
                ItemField("CharacterHeight", "Height", FieldKind.Decimal),
                ItemField("CharacterHead", "Head", FieldKind.Decimal),
                ItemField("CharacterProportions", "Proportions", FieldKind.Decimal),
            ),
        ),
    )

    private val bookkeepingColumns = setOf("FirstRecorded", "LastRecorded")
    private val timestampColumns = setOf("Created", "Updated", "JoinDate", "LastOnline", "CreatedAt", "ModifiedAt")

    fun hasHandWrittenFields(type: ItemType) = type in handWritten

    fun sectionsFor(type: ItemType, columns: List<ColumnInfo>): List<FieldSection> {
        handWritten[type]?.let { return it }
        val fields = columns
            .filter { it.name !in bookkeepingColumns && !it.declaredType.equals("BLOB", ignoreCase = true) }
            .map { column ->
                ItemField(
                    column = column.name,
                    label = RobloxEnums.prettify(column.name),
                    kind = kindFromColumn(column),
                    required = column.notNull && column.defaultValue == null,
                )
            }
        return listOf(FieldSection("Columns", fields))
    }

    private fun kindFromColumn(column: ColumnInfo): FieldKind = when {
        column.name == "Id" -> FieldKind.Id
        column.name in timestampColumns || column.name.endsWith("Timestamp") -> FieldKind.Timestamp
        column.declaredType.equals("INTEGER", ignoreCase = true) -> FieldKind.WholeNumber
        column.declaredType.equals("NUMERIC", ignoreCase = true) ||
            column.declaredType.equals("REAL", ignoreCase = true) -> FieldKind.Decimal
        else -> FieldKind.SingleLineText
    }
}
