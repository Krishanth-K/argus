import QtQuick
import org.kde.plasma.workspace.dbus as DBus

Item {
    id: helper
    signal offered()
    property int remaining: 0
    property int generation: 0

    function cancel() {
        ++generation
        remaining = 0
        poll.stop()
    }

    function check() {
        cancel()
        remaining = 12
        poll.start()
    }

    Component.onCompleted: check()

    // Either the greeter or the user service can receive resume first.
    Timer {
        id: poll
        interval: 250
        onTriggered: {
            const cycle = helper.generation
            const reply = DBus.SessionBus.asyncCall({
                service: "org.faceid.Wake", path: "/Wake",
                iface: "org.faceid.Wake", member: "Claim"
            })
            function done() {
                if (cycle !== helper.generation || reply.isError)
                    return
                if (reply.value === true)
                    helper.offered()
                else if (--helper.remaining > 0)
                    poll.restart()
            }
            if (reply.isFinished)
                done()
            else
                reply.finished.connect(done)
        }
    }
}
