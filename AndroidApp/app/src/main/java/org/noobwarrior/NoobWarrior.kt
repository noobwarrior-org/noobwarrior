package org.noobwarrior

object NoobWarrior {
    external fun init(dataDir: String): Boolean
    external fun shutdown()
    external fun ping(): String

    external fun startServer(): Boolean
    external fun stopServer()
    external fun isServerRunning(): Boolean
    external fun httpPort(): Int
}
