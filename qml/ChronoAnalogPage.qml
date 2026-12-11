import QtQuick 2.15

// ChronoAnalogPage.qml — page 5: analog clock (Canvas instead of SVG, same
// drawing technique as the HTML mockup: 60 tick marks, hour/minute/second
// hands, golden hub), UTC/LOCAL buttons on either side (instead of a
// combined toggle in the middle — the button itself already shows which
// view is active, so there's no need for a separate "View: ..." text
// anymore), and a decorative "stardate" line right-aligned.
//
// BUGFIX (Wilfred, 2026-08-16): same bug as in ChronoDigitalPage.qml —
// displayDate() simply returned the raw new Date() in "UTC" mode, and
// further down that is read out with LOCAL getters (getHours() etc.) to
// draw the hands, so the "UTC" button actually showed local time. In the
// other mode (was hardcoded "CEST") 2 hours were additionally added on top
// of that (already local) time — doubly shifted, and wrong outside
// daylight saving time. Fix: for "UTC" the Date value is shifted by its own
// timezone offset so the existing local getters still return the correct
// UTC time; the other button ("LOCAL", was "CEST") now simply returns the
// raw system time, without a manual offset — the Pi's own timezone setting
// already handles the CET/CEST switch.
//
// Constellation background: the same real star catalog + Alt/Az
// calculation as SkyplotPage.qml (same time, same GPS position), drawn
// BEHIND the dial's tick marks/hands — so literally the night sky above
// the installation site at this moment, not a made-up pattern. Brightness
// of lines/stars matched to the skyplot page on request (same rgba
// values). Deliberately no separate Theme/singleton reuse (the project
// avoids QML singletons, see the project brief) — the astronomy functions
// are duplicated here, just like on the other self-contained pages.

Item {
    id: page

    property real uiScale: 1.0
    property color colBg: "#000000"
    property color colTile: "#1b1e29"
    property color colBorder: "#4a5066"
    property color colInk: "#c9cedd"
    property color colInkDim: "#7d8296"
    property color colGold: "#f3714f"
    property color colIce: "#80c8ec"

    property string tzMode: "LOCAL"
    property date now: new Date()

    Timer {
        interval: 1000
        running: true
        repeat: true
        onTriggered: page.now = new Date()
    }

    // Note: deliberately uses a fresh new Date() instead of the once-per-
    // second updated page.now — the second hand needs millisecond precision
    // to glide smoothly instead of jumping every second (see the Canvas
    // Timer further down, which now repaints much more frequently).
    function displayDate() {
        var raw = new Date()
        if (page.tzMode === "UTC") {
            // Further down (onPaint), d is read out with the LOCAL getters
            // (getHours()/getMinutes()/getSeconds()) to draw the hands. By
            // shifting the timestamp here by its own timezone offset, those
            // same local getters still return the correct UTC time — no
            // separate UTC drawing code needed.
            return new Date(raw.getTime() + raw.getTimezoneOffset() * 60000)
        }
        return raw
    }

    function stardateFor(d) {
        var dayStart = new Date(d.getFullYear(), d.getMonth(), d.getDate())
        var dayFrac = (d.getTime() - dayStart.getTime()) / 86400000
        return 40000 + dayFrac * 30
    }

    // --- constellation background: own 30s time clock (separate from
    // the second-ticking "now" above) — same reason as on the skyplot
    // page: star positions shift so slowly that recomputing every
    // second would be needlessly heavy.
    property date skyNow: new Date()
    Timer { interval: 30000; running: true; repeat: true; onTriggered: page.skyNow = new Date() }

    property bool hasPos: gpsdoModel.hasGpsPosition
    property real obsLat: gpsdoModel.gpsLatitude
    property real obsLon: gpsdoModel.gpsLongitude

    // Precomputed star positions (only updated on skyNow/hasPos/obsLat/
    // obsLon changes, so at most 1x/30s) — the clock itself now repaints
    // much more often (for the smooth second hand, see below), and we
    // don't want to recompute sines for all the stars 20-25x/sec.
    property var skyPositions: ({})

    // Same catalog + line segments as SkyplotPage.qml — see there for the
    // source attribution of the J2000 RA/Dec/magnitude values.
    property var starCatalog: ({
        dubhe:  [11.062, 61.75, 1.8],  merak: [11.031, 56.38, 2.4],
        phecda: [11.897, 53.70, 2.4],  megrez: [12.257, 57.03, 3.3],
        alioth: [12.900, 55.97, 1.8],  mizar: [13.399, 54.93, 2.2],
        alkaid: [13.792, 49.31, 1.9],
        polaris: [2.530, 89.26, 2.0],  yildun: [17.537, 86.59, 4.4],
        epsUmi: [16.767, 82.04, 4.2],  zetaUmi: [15.735, 77.79, 4.3],
        etaUmi: [16.292, 75.76, 5.0],  pherkad: [15.345, 71.83, 3.0],
        kochab: [14.845, 74.16, 2.1],
        caph: [0.153, 59.15, 2.3],  schedar: [0.675, 56.54, 2.2],
        gammaCas: [0.945, 60.72, 2.5],  ruchbah: [1.430, 60.24, 2.7],
        segin: [1.907, 63.67, 3.4],
        betelgeuse: [5.920, 7.40, 0.5],  bellatrix: [5.418, 6.35, 1.6],
        mintaka: [5.533, -0.30, 2.2],  alnilam: [5.603, -1.20, 1.7],
        alnitak: [5.680, -1.95, 1.9],  saiph: [5.795, -9.67, 2.1],
        rigel: [5.242, -8.20, 0.1],
        deneb: [20.690, 45.28, 1.3],  sadr: [20.370, 40.26, 2.2],
        albireo: [19.512, 27.96, 3.1],  gienah: [20.770, 33.97, 2.5],
        deltaCyg: [19.750, 45.13, 2.9],
        regulus: [10.140, 11.97, 1.4],  denebola: [11.818, 14.57, 2.1],
        algieba: [10.333, 19.84, 2.0],  zosma: [11.235, 20.52, 2.6],
        chertan: [11.237, 15.43, 3.3],  adhafera: [10.278, 23.42, 3.4],
        epsLeo: [9.765, 23.77, 3.0],
        antares: [16.490, -26.43, 1.1],  graffias: [16.090, -19.80, 2.6],
        dschubba: [16.005, -22.62, 2.3],  tauSco: [16.598, -28.22, 2.8],
        epsSco: [16.837, -34.29, 2.3],  muSco: [16.865, -38.04, 3.0],
        zetaSco: [16.910, -42.36, 3.6],  shaula: [17.560, -37.10, 1.6],
        acrux: [12.443, -63.10, 0.8],  gacrux: [12.520, -57.11, 1.6],
        mimosa: [12.795, -59.69, 1.3],  deltaCru: [12.252, -58.75, 2.8],
        sirius: [6.752, -16.72, -1.5],  mirzam: [6.378, -17.96, 2.0],
        wezen: [7.140, -26.39, 1.8],  adhara: [6.977, -28.97, 1.5],
        aludra: [7.402, -29.30, 2.5],
        vega: [18.615, 38.78, 0.0],  sheliak: [18.835, 33.36, 3.5],
        sulafat: [18.982, 32.69, 3.2],  zetaLyr: [18.747, 37.60, 4.3],
        delta2Lyr: [18.908, 36.90, 4.2],
        castor: [7.577, 31.89, 1.6],  pollux: [7.755, 28.03, 1.1],
        alhena: [6.628, 16.40, 1.9],  wasat: [7.335, 21.98, 3.5],
        mebsuta: [6.732, 25.13, 3.1],  tejat: [6.382, 22.51, 2.9],
        aldebaran: [4.598, 16.51, 0.9],  elnath: [5.438, 28.61, 1.7],
        zetaTau: [5.627, 21.14, 3.0],  epsTau: [4.477, 19.18, 3.5],
        arcturus: [14.262, 19.18, -0.1],  izar: [14.750, 27.07, 2.4],
        seginus: [14.535, 38.32, 3.0],  nekkar: [15.032, 40.39, 3.5],
        deltaBoo: [15.258, 33.31, 3.5]
    })

    property var constellationLines: ([
        [["dubhe","merak"],["merak","phecda"],["phecda","megrez"],["megrez","dubhe"],
         ["megrez","alioth"],["alioth","mizar"],["mizar","alkaid"]],
        [["polaris","yildun"],["yildun","epsUmi"],["epsUmi","zetaUmi"],["zetaUmi","etaUmi"],
         ["etaUmi","pherkad"],["pherkad","kochab"],["kochab","zetaUmi"]],
        [["caph","schedar"],["schedar","gammaCas"],["gammaCas","ruchbah"],["ruchbah","segin"]],
        [["betelgeuse","bellatrix"],["bellatrix","mintaka"],["mintaka","alnilam"],["alnilam","alnitak"],
         ["alnitak","betelgeuse"],["mintaka","rigel"],["alnitak","saiph"],["rigel","saiph"]],
        [["deneb","sadr"],["sadr","albireo"],["deltaCyg","sadr"],["sadr","gienah"]],
        [["epsLeo","adhafera"],["adhafera","algieba"],["algieba","regulus"],
         ["algieba","zosma"],["zosma","denebola"],["zosma","chertan"],["chertan","regulus"]],
        [["graffias","dschubba"],["dschubba","antares"],["antares","tauSco"],["tauSco","epsSco"],
         ["epsSco","muSco"],["muSco","zetaSco"],["zetaSco","shaula"]],
        [["gacrux","acrux"],["mimosa","deltaCru"]],
        [["mirzam","sirius"],["sirius","wezen"],["wezen","adhara"],["adhara","aludra"]],
        [["vega","zetaLyr"],["zetaLyr","delta2Lyr"],["delta2Lyr","sulafat"],["sulafat","sheliak"],["sheliak","zetaLyr"]],
        [["castor","pollux"],["pollux","wasat"],["wasat","alhena"],["wasat","mebsuta"],["mebsuta","tejat"]],
        [["epsTau","aldebaran"],["aldebaran","elnath"],["elnath","zetaTau"]],
        [["arcturus","izar"],["izar","nekkar"],["nekkar","seginus"],["seginus","arcturus"],["arcturus","deltaBoo"]]
    ])

    function julianDate(d) {
        var y = d.getUTCFullYear(), m = d.getUTCMonth() + 1, day = d.getUTCDate()
        var dayFrac2 = (d.getUTCHours() + d.getUTCMinutes() / 60 + d.getUTCSeconds() / 3600) / 24
        if (m <= 2) { y -= 1; m += 12 }
        var A = Math.floor(y / 100)
        var B = 2 - A + Math.floor(A / 4)
        return Math.floor(365.25 * (y + 4716)) + Math.floor(30.6001 * (m + 1)) + day + dayFrac2 + B - 1524.5
    }

    function gmstHours(jd) {
        var T = (jd - 2451545.0) / 36525.0
        var gmst = 280.46061837 + 360.98564736629 * (jd - 2451545.0) + 0.000387933 * T * T - (T * T * T) / 38710000.0
        gmst = gmst % 360
        if (gmst < 0) gmst += 360
        return gmst / 15.0
    }

    function altAzFor(raH, decDeg, jd) {
        var lst = page.gmstHours(jd) + page.obsLon / 15.0
        lst = ((lst % 24) + 24) % 24
        var haRad = (lst - raH) * 15.0 * Math.PI / 180
        var decRad = decDeg * Math.PI / 180
        var latRad = page.obsLat * Math.PI / 180
        var sinAlt = Math.sin(decRad) * Math.sin(latRad) + Math.cos(decRad) * Math.cos(latRad) * Math.cos(haRad)
        sinAlt = Math.max(-1, Math.min(1, sinAlt))
        var alt = Math.asin(sinAlt)
        var cosAz = (Math.sin(decRad) - Math.sin(latRad) * Math.sin(alt)) / (Math.cos(latRad) * Math.cos(alt))
        cosAz = Math.max(-1, Math.min(1, cosAz))
        var az = Math.acos(cosAz)
        if (Math.sin(haRad) > 0) az = 2 * Math.PI - az
        return { alt: alt * 180 / Math.PI, az: az * 180 / Math.PI }
    }

    function recomputeSkyPositions() {
        if (!page.hasPos) { page.skyPositions = {}; return }
        var jd = page.julianDate(page.skyNow)
        var pos = {}
        for (var name in page.starCatalog) {
            var st = page.starCatalog[name]
            var aa = page.altAzFor(st[0], st[1], jd)
            if (aa.alt > 0) pos[name] = aa
        }
        page.skyPositions = pos
    }

    Component.onCompleted: page.recomputeSkyPositions()

    // Background deliberately transparent — the shared starfield/corner-
    // glow background is already behind the swipeable pages in main.qml.
    Rectangle {
        anchors.fill: parent
        color: "transparent"

        Column {
            anchors.fill: parent
            anchors.margins: 12 * page.uiScale
            spacing: 6 * page.uiScale

            PageTitle {
                width: parent.width
                uiScale: page.uiScale
                colIce: page.colIce
                colGold: page.colGold
                text: "Chronometer — analog"
            }

            // --- UTC/LOCAL buttons on either side instead of combined in the middle ---
            Item {
                id: toggleRow
                width: parent.width
                height: 32 * page.uiScale

                Rectangle {
                    id: utcBtn
                    anchors.left: parent.left
                    height: parent.height
                    width: utcLabel.implicitWidth + 26 * page.uiScale
                    radius: height / 2
                    color: page.tzMode === "UTC" ? page.colIce : page.colTile
                    border.width: 2 * page.uiScale
                    border.color: page.tzMode === "UTC" ? page.colIce : page.colBorder
                    Behavior on color { ColorAnimation { duration: 150 } }

                    Text {
                        id: utcLabel
                        anchors.centerIn: parent
                        text: "UTC"
                        color: page.tzMode === "UTC" ? "#06232f" : page.colInkDim
                        font.pixelSize: 14 * page.uiScale
                        font.bold: true
                        font.letterSpacing: 1 * page.uiScale
                    }
                    MouseArea { anchors.fill: parent; onClicked: page.tzMode = "UTC" }
                }

                Rectangle {
                    id: localBtn
                    anchors.right: parent.right
                    height: parent.height
                    width: localLabel.implicitWidth + 26 * page.uiScale
                    radius: height / 2
                    color: page.tzMode === "LOCAL" ? page.colIce : page.colTile
                    border.width: 2 * page.uiScale
                    border.color: page.tzMode === "LOCAL" ? page.colIce : page.colBorder
                    Behavior on color { ColorAnimation { duration: 150 } }

                    Text {
                        id: localLabel
                        anchors.centerIn: parent
                        text: "LOCAL"
                        color: page.tzMode === "LOCAL" ? "#06232f" : page.colInkDim
                        font.pixelSize: 14 * page.uiScale
                        font.bold: true
                        font.letterSpacing: 1 * page.uiScale
                    }
                    MouseArea { anchors.fill: parent; onClicked: page.tzMode = "LOCAL" }
                }
            }

            Canvas {
                id: clock
                width: parent.width
                // Even more room for the dial: no separate "View: ..."
                // line anymore (the button already shows that), so one
                // fewer element and one fewer spacing gap than before.
                height: parent.height - 24 * page.uiScale - toggleRow.height - stardateRow.height - 3 * (6 * page.uiScale)

                function hand(ctx, cx, cy, angle, len, width, color, tail) {
                    var x2 = cx + len * Math.sin(angle)
                    var y2 = cy - len * Math.cos(angle)
                    var x1 = cx - tail * Math.sin(angle)
                    var y1 = cy + tail * Math.cos(angle)
                    ctx.beginPath()
                    ctx.moveTo(x1, y1)
                    ctx.lineTo(x2, y2)
                    ctx.strokeStyle = color
                    ctx.lineWidth = width
                    ctx.lineCap = "round"
                    ctx.stroke()
                }

                onPaint: {
                    var ctx = getContext("2d")
                    var W = width, H = height
                    ctx.clearRect(0, 0, W, H)
                    var cx = W / 2, cy = H / 2
                    var R = Math.min(W, H) / 2 - 4 * page.uiScale

                    // --- constellations, faint, BEHIND the dial ------------
                    // Same polar projection as the skyplot (az=0/North at
                    // the top, elevation 90°=center) — so it happens to
                    // line up exactly with "12 o'clock at the top" on this
                    // clock. Function declared outside the if block (no
                    // block-scoped function declarations — same style as
                    // polar() on the skyplot page).
                    function skyPolar(el, az) {
                        var rad = R * (1 - el / 90)
                        var a = (az - 90) * Math.PI / 180
                        return [cx + rad * Math.cos(a), cy + rad * Math.sin(a)]
                    }
                    if (page.hasPos) {
                        // Precomputed/cached positions (page.recomputeSkyPositions,
                        // at most 1x/30s) — don't recompute here, this
                        // onPaint block now runs much more often (second hand).
                        var pos = page.skyPositions

                        ctx.strokeStyle = "rgba(210,220,255,0.55)"
                        ctx.lineWidth = 1.3 * page.uiScale
                        for (var c = 0; c < page.constellationLines.length; c++) {
                            var segs = page.constellationLines[c]
                            for (var l = 0; l < segs.length; l++) {
                                var a1 = pos[segs[l][0]], a2 = pos[segs[l][1]]
                                if (!a1 || !a2) continue
                                var p1 = skyPolar(a1.alt, a1.az), p2 = skyPolar(a2.alt, a2.az)
                                ctx.beginPath(); ctx.moveTo(p1[0], p1[1]); ctx.lineTo(p2[0], p2[1]); ctx.stroke()
                            }
                        }

                        for (var starName in pos) {
                            var mag = page.starCatalog[starName][2]
                            var sp = skyPolar(pos[starName].alt, pos[starName].az)
                            var sr = Math.max(1.1, (3.0 - mag * 0.35)) * page.uiScale
                            ctx.beginPath()
                            ctx.arc(sp[0], sp[1], sr, 0, 2 * Math.PI)
                            ctx.fillStyle = "rgba(255,255,255,0.98)"
                            ctx.fill()
                            ctx.beginPath()
                            ctx.arc(sp[0], sp[1], sr * 2.2, 0, 2 * Math.PI)
                            ctx.fillStyle = "rgba(210,225,255,0.18)"
                            ctx.fill()
                        }
                    }

                    ctx.beginPath()
                    ctx.arc(cx, cy, R, 0, 2 * Math.PI)
                    ctx.strokeStyle = page.colIce
                    ctx.lineWidth = 2 * page.uiScale
                    ctx.stroke()

                    for (var i = 0; i < 60; i++) {
                        var a = (i / 60) * 2 * Math.PI
                        var major = (i % 5 === 0)
                        var rOuter = R - 2 * page.uiScale
                        var rInner = major ? R - 14 * page.uiScale : R - 7 * page.uiScale
                        var x1 = cx + rInner * Math.sin(a), y1 = cy - rInner * Math.cos(a)
                        var x2 = cx + rOuter * Math.sin(a), y2 = cy - rOuter * Math.cos(a)
                        ctx.beginPath()
                        ctx.moveTo(x1, y1)
                        ctx.lineTo(x2, y2)
                        var hourIdx = Math.round(i / 5) % 12
                        var quadrantGold = (hourIdx === 0 || hourIdx === 3 || hourIdx === 6 || hourIdx === 9)
                        ctx.strokeStyle = major ? (quadrantGold ? page.colGold : page.colIce) : "#4a5066"
                        ctx.lineWidth = major ? 3 * page.uiScale : 1.5 * page.uiScale
                        ctx.stroke()
                    }

                    var d = page.displayDate()
                    var h = d.getHours() % 12
                    var m = d.getMinutes()
                    // Include milliseconds instead of only whole seconds —
                    // that's what makes the second hand (and, incidentally,
                    // the minute hand) glide smoothly instead of jumping.
                    var s = d.getSeconds() + d.getMilliseconds() / 1000
                    var hAngle = ((h + m / 60) / 12) * 2 * Math.PI
                    var mAngle = ((m + s / 60) / 60) * 2 * Math.PI
                    var sAngle = (s / 60) * 2 * Math.PI

                    clock.hand(ctx, cx, cy, hAngle, R * 0.5, 5 * page.uiScale, page.colInk, R * 0.12)
                    clock.hand(ctx, cx, cy, mAngle, R * 0.72, 3.5 * page.uiScale, page.colIce, R * 0.14)
                    clock.hand(ctx, cx, cy, sAngle, R * 0.8, 1.5 * page.uiScale, page.colGold, R * 0.16)

                    ctx.beginPath()
                    ctx.arc(cx, cy, 6 * page.uiScale, 0, 2 * Math.PI)
                    ctx.fillStyle = page.colGold
                    ctx.fill()
                }

                // 40ms == 25fps: smooth enough for a gliding second hand,
                // still well within what a Pi 3B+ can handle for this
                // simple Canvas drawing (the heavy star trigonometry is no
                // longer in this path, see the skyPositions cache above).
                Timer {
                    interval: 40
                    running: true
                    repeat: true
                    onTriggered: clock.requestPaint()
                }
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                Connections {
                    target: page
                    function onSkyNowChanged() { page.recomputeSkyPositions() }
                    function onHasPosChanged() { page.recomputeSkyPositions() }
                    function onObsLatChanged() { page.recomputeSkyPositions() }
                    function onObsLonChanged() { page.recomputeSkyPositions() }
                }
            }

            // --- stardate right-aligned (no "View:" line anymore) ---
            Row {
                id: stardateRow
                anchors.right: parent.right
                spacing: 6 * page.uiScale

                Text {
                    text: "STARDATE"
                    color: page.colGold
                    font.pixelSize: 11 * page.uiScale
                    font.letterSpacing: 1
                    font.bold: true
                }
                Text {
                    text: page.stardateFor(page.now).toFixed(2)
                    color: page.colInk
                    font.family: "monospace"
                    font.pixelSize: 12 * page.uiScale
                }
            }
        }
    }
}
