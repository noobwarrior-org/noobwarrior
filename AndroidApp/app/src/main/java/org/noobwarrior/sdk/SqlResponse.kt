package org.noobwarrior.sdk

enum class SqlResponse {
    Failed,
    Success,
    CantOpen,
    DidNothing,
    DatabaseFailed,
    ConstraintViolation,
    Busy,
    Misuse,
    NotFound,
    BlobTooLarge,
    MissingBlob,
    BlobOpenFailed,
    BlobCompressionFailed,
    BlobDecompressionFailed;

    val succeeded: Boolean
        get() = this == Success || this == DidNothing

    companion object {
        fun fromCode(code: Int): SqlResponse = entries.getOrElse(code) { Failed }
    }
}

class EmuDatabaseException(val response: SqlResponse, message: String) : Exception(message)
