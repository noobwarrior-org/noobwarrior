package org.noobwarrior.sdk

object FileTypes {
    private class Signature(val extension: String, val offset: Int, val bytes: ByteArray)

    private fun signature(extension: String, text: String, offset: Int = 0) =
        Signature(extension, offset, text.toByteArray(Charsets.ISO_8859_1))

    private val signatures = listOf(
        signature("rbxm", "<roblox!"),
        signature("rbxmx", "<roblox"),
        signature("png", "\u0089PNG"),
        signature("jpg", "ÿØÿ"),
        signature("gif", "GIF8"),
        signature("webp", "WEBP", offset = 8),
        signature("ogg", "OggS"),
        signature("mp3", "ID3"),
        signature("wav", "WAVE", offset = 8),
        signature("webm", "\u001AEß£"),
        signature("mesh", "version "),
    )

    fun extensionFor(bytes: ByteArray): String =
        signatures.firstOrNull { matches(bytes, it) }?.extension ?: "bin"

    private fun matches(bytes: ByteArray, signature: Signature): Boolean {
        if (bytes.size < signature.offset + signature.bytes.size) return false
        return signature.bytes.indices.all { bytes[signature.offset + it] == signature.bytes[it] }
    }
}
