package org.noobwarrior.sdk

data class ChoiceOption(val value: Long, val label: String)

object RobloxEnums {
    private val labelOverrides = mapOf(
        "TShirt" to "T-Shirt",
        "TShirtAccessory" to "T-Shirt Accessory",
        "Lua" to "Lua Script",
        "Gamepass" to "Game Pass",
    )

    fun prettify(enumName: String): String {
        labelOverrides[enumName]?.let { return it }
        val words = StringBuilder()
        enumName.forEachIndexed { index, char ->
            val previous = enumName.getOrNull(index - 1)
            val next = enumName.getOrNull(index + 1)
            val startsWord = index > 0 && char.isUpperCase() &&
                (previous?.isLowerCase() == true || (previous?.isUpperCase() == true && next?.isLowerCase() == true))
            if (startsWord) words.append(' ')
            words.append(char)
        }
        return words.toString()
    }

    private fun options(vararg entries: Pair<String, Long>): List<ChoiceOption> =
        entries.map { (name, value) -> ChoiceOption(value, prettify(name)) }

    val assetType: List<ChoiceOption> = options(
        "None" to 0, "Image" to 1, "TShirt" to 2, "Audio" to 3, "Mesh" to 4, "Lua" to 5,
        "Hat" to 8, "Place" to 9, "Model" to 10, "Shirt" to 11, "Pants" to 12,
        "Decal" to 13, "Head" to 17, "Face" to 18, "Gear" to 19, "Badge" to 21,
        "Animation" to 24, "Torso" to 27, "RightArm" to 28, "LeftArm" to 29,
        "LeftLeg" to 30, "RightLeg" to 31, "Package" to 32, "Gamepass" to 34,
        "Plugin" to 38, "MeshPart" to 40, "HairAccessory" to 41, "FaceAccessory" to 42,
        "NeckAccessory" to 43, "ShoulderAccessory" to 44, "FrontAccessory" to 45,
        "BackAccessory" to 46, "WaistAccessory" to 47, "ClimbAnimation" to 48,
        "DeathAnimation" to 49, "FallAnimation" to 50, "IdleAnimation" to 51,
        "JumpAnimation" to 52, "RunAnimation" to 53, "SwimAnimation" to 54,
        "WalkAnimation" to 55, "PoseAnimation" to 56, "EarAccessory" to 57,
        "EyeAccessory" to 58, "EmoteAnimation" to 61, "Video" to 62, "TShirtAccessory" to 64,
        "ShirtAccessory" to 65, "PantsAccessory" to 66, "JacketAccessory" to 67,
        "SweaterAccessory" to 68, "ShortsAccessory" to 69, "LeftShoeAccessory" to 70,
        "RightShoeAccessory" to 71, "DressSkirtAccessory" to 72, "FontFamily" to 73,
        "EyebrowAccessory" to 76, "EyelashAccessory" to 77, "MoodAnimation" to 78,
        "DynamicHead" to 79, "FaceMakeup" to 88, "LipMakeup" to 89, "EyeMakeup" to 90,
        "SolidModel" to 100,
    )

    val bundleType: List<ChoiceOption> = options(
        "None" to 0, "BodyParts" to 1, "Animations" to 2, "Shoes" to 3, "DynamicHead" to 4, "DynamicHeadAvatar" to 5,
    )

    val currencyType: List<ChoiceOption> = options("Default" to 0, "Robux" to 1, "Tix" to 2)

    val membershipType: List<ChoiceOption> = options(
        "None" to 0, "BuildersClub" to 1, "TurboBuildersClub" to 2, "OutrageousBuildersClub" to 3, "Premium" to 4,
    )

    val bodyType: List<ChoiceOption> = listOf(ChoiceOption(0, "R6"), ChoiceOption(1, "R15"))
}
