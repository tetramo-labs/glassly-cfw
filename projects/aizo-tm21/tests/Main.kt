import com.glassly.bluetoothsdk.controllers.AizoSession
import com.glassly.bluetoothsdk.controllers.AizoSession.Action

fun main(args: Array<String>) {
    val replay = args.contentEquals(arrayOf("--replay"))
    val app = AizoSession()
    app.start(true, 0)
    fun write(data: ByteArray) = println(data.joinToString("") { "%02x".format(it) })
    write(AizoSession.authorization())
    val gestures = mutableListOf<String>()
    val battery = mutableListOf<Boolean>()
    while (true) {
        val line = readln()
        if (line == "end") break
        val bytes = line.chunked(2).map { it.toInt(16).toByte() }.toByteArray()
        for (action in app.receive(bytes, 1000)) {
            when (action) {
                is Action.Write -> write(action.bytes)
                is Action.Battery -> {
                    if (!replay) check(action.level == 63)
                    battery.add(action.charging)
                }
                is Action.Gesture -> gestures.add(action.name)
                Action.Ready, Action.VerifyTouch -> Unit
                else -> error("unexpected action $action")
            }
        }
    }
    if (replay) {
        check(app.ready && battery == listOf(false))
        gestures.forEach { println("gesture $it") }
        return
    }
    check(app.ready && battery == listOf(false, true, false))
    check(gestures == listOf("single_tap", "double_tap", "long_press", "tap_end", "swipe_up", "swipe_down"))
}
