import QtQuick 2.15

// SkyplotPage.qml — page 2: polar diagram of all visible satellites
// (UBX NAV-SVINFO via GpsdoModel.satellites), colored by CN0
// (signal strength). Canvas-based, same polar projection as the SVG version
// in the HTML mockup (elevation 90°=center, 0°=edge; north up).
//
// Position-deviation track (green, added on request 12-10-2026, cf. the
// "Deviation Map" in u-center): reuses the same center point/circles as
// the elevation rings above, but with its own distance meaning (see
// GpsdoModel::positionDeviationTrack()/updatePositionDeviationTrack()).
// The most recently received point is always in the center — older
// points shift around it again with each new fix, instead of being
// plotted against a fixed reference point (such as the Survey-In average).
//
// Ring scale (12-12-2026, replaced the original auto-scaling at Wilfred's
// request): FIXED at 0.5m/1m/1.5m for the inner/middle/outer ring,
// instead of scaling to the current spread of points. The auto-scaling
// version always made the track fill the available rings regardless of
// actual accuracy (a bad fix looked the same size on screen as a good
// one) — with fixed rings, you instead SEE the Survey-In converge over
// time as the track visibly shrinks from outside the 1.5m ring inward,
// eventually clustering inside the 0.5m one.
//
// Constellation overlay ("star, line, star"): a small, real star catalog
// (J2000 RA/Dec, from fixed-star reference tables) that is converted to
// Alt/Az via the classic Local-Sidereal-Time formula for the current UTC
// time + the real GPS position (NAV-POSLLH via
// GpsdoModel.gpsLatitude/gpsLongitude — so a fix with position is
// required, not just made up). Precession/nutation/refraction/proper
// motion are deliberately ignored (negligible at this scale/accuracy) —
// this is a decorative but astronomically correct placement, not a
// navigation tool. Stars/lines below the horizon (alt<=0) are not drawn.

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

    // Changed on request from the original blue scale to yellow — same
    // 5-step buildup (dark=weak -> bright=strong), only the color family
    // differs. The top stop is deliberately the same shade (#ffe600) as
    // the bright-yellow "active in fix" marker below: a strong AND used
    // signal should also look the part.
    function cn0Color(cn0) {
        var stops = ["#221b02", "#4a3c05", "#7a640a", "#c9a812", "#ffe600"]
        var idx = Math.min(stops.length - 1, Math.floor((cn0 / 50) * stops.length))
        return stops[Math.max(0, idx)]
    }

    // --- live time (for the star positions) + GPS position ----------------
    property date now: new Date()
    Timer { interval: 30000; running: true; repeat: true; onTriggered: page.now = new Date() }

    property bool hasPos: gpsdoModel.hasGpsPosition
    property real obsLat: gpsdoModel.gpsLatitude
    property real obsLon: gpsdoModel.gpsLongitude

    // --- star catalog: name -> [RA in hours, Dec in degrees, magnitude] ----
    // J2000 coordinates of the bright stars that make up the familiar figures.
    property var starCatalog: ({
        // Ursa Major
        dubhe:  [11.062, 61.75, 1.8],  merak: [11.031, 56.38, 2.4],
        phecda: [11.897, 53.70, 2.4],  megrez: [12.257, 57.03, 3.3],
        alioth: [12.900, 55.97, 1.8],  mizar: [13.399, 54.93, 2.2],
        alkaid: [13.792, 49.31, 1.9],
        // Ursa Minor
        polaris: [2.530, 89.26, 2.0],  yildun: [17.537, 86.59, 4.4],
        epsUmi: [16.767, 82.04, 4.2],  zetaUmi: [15.735, 77.79, 4.3],
        etaUmi: [16.292, 75.76, 5.0],  pherkad: [15.345, 71.83, 3.0],
        kochab: [14.845, 74.16, 2.1],
        // Cassiopeia
        caph: [0.153, 59.15, 2.3],  schedar: [0.675, 56.54, 2.2],
        gammaCas: [0.945, 60.72, 2.5],  ruchbah: [1.430, 60.24, 2.7],
        segin: [1.907, 63.67, 3.4],
        // Orion
        betelgeuse: [5.920, 7.40, 0.5],  bellatrix: [5.418, 6.35, 1.6],
        mintaka: [5.533, -0.30, 2.2],  alnilam: [5.603, -1.20, 1.7],
        alnitak: [5.680, -1.95, 1.9],  saiph: [5.795, -9.67, 2.1],
        rigel: [5.242, -8.20, 0.1],
        // Cygnus (Northern Cross)
        deneb: [20.690, 45.28, 1.3],  sadr: [20.370, 40.26, 2.2],
        albireo: [19.512, 27.96, 3.1],  gienah: [20.770, 33.97, 2.5],
        deltaCyg: [19.750, 45.13, 2.9],
        // Leo
        regulus: [10.140, 11.97, 1.4],  denebola: [11.818, 14.57, 2.1],
        algieba: [10.333, 19.84, 2.0],  zosma: [11.235, 20.52, 2.6],
        chertan: [11.237, 15.43, 3.3],  adhafera: [10.278, 23.42, 3.4],
        epsLeo: [9.765, 23.77, 3.0],
        // Scorpius
        antares: [16.490, -26.43, 1.1],  graffias: [16.090, -19.80, 2.6],
        dschubba: [16.005, -22.62, 2.3],  tauSco: [16.598, -28.22, 2.8],
        epsSco: [16.837, -34.29, 2.3],  muSco: [16.865, -38.04, 3.0],
        zetaSco: [16.910, -42.36, 3.6],  shaula: [17.560, -37.10, 1.6],
        // Crux
        acrux: [12.443, -63.10, 0.8],  gacrux: [12.520, -57.11, 1.6],
        mimosa: [12.795, -59.69, 1.3],  deltaCru: [12.252, -58.75, 2.8],
        // Canis Major
        sirius: [6.752, -16.72, -1.5],  mirzam: [6.378, -17.96, 2.0],
        wezen: [7.140, -26.39, 1.8],  adhara: [6.977, -28.97, 1.5],
        aludra: [7.402, -29.30, 2.5],
        // Lyra
        vega: [18.615, 38.78, 0.0],  sheliak: [18.835, 33.36, 3.5],
        sulafat: [18.982, 32.69, 3.2],  zetaLyr: [18.747, 37.60, 4.3],
        delta2Lyr: [18.908, 36.90, 4.2],
        // Gemini
        castor: [7.577, 31.89, 1.6],  pollux: [7.755, 28.03, 1.1],
        alhena: [6.628, 16.40, 1.9],  wasat: [7.335, 21.98, 3.5],
        mebsuta: [6.732, 25.13, 3.1],  tejat: [6.382, 22.51, 2.9],
        // Taurus (partial)
        aldebaran: [4.598, 16.51, 0.9],  elnath: [5.438, 28.61, 1.7],
        zetaTau: [5.627, 21.14, 3.0],  epsTau: [4.477, 19.18, 3.5],
        // Boötes (partial)
        arcturus: [14.262, 19.18, -0.1],  izar: [14.750, 27.07, 2.4],
        seginus: [14.535, 38.32, 3.0],  nekkar: [15.032, 40.39, 3.5],
        deltaBoo: [15.258, 33.31, 3.5]
    })

    // Each element = 1 constellation: a series of line segments (pairs of
    // catalog names) that together form the familiar stick figure.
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

    // --- astronomy: Julian date -> Greenwich sidereal time -> Alt/Az -------
    function julianDate(d) {
        var y = d.getUTCFullYear(), m = d.getUTCMonth() + 1, day = d.getUTCDate()
        var dayFrac = (d.getUTCHours() + d.getUTCMinutes() / 60 + d.getUTCSeconds() / 3600) / 24
        if (m <= 2) { y -= 1; m += 12 }
        var A = Math.floor(y / 100)
        var B = 2 - A + Math.floor(A / 4)
        return Math.floor(365.25 * (y + 4716)) + Math.floor(30.6001 * (m + 1)) + day + dayFrac + B - 1524.5
    }

    function gmstHours(jd) {
        var T = (jd - 2451545.0) / 36525.0
        var gmst = 280.46061837 + 360.98564736629 * (jd - 2451545.0) + 0.000387933 * T * T - (T * T * T) / 38710000.0
        gmst = gmst % 360
        if (gmst < 0) gmst += 360
        return gmst / 15.0
    }

    // Returns {alt, az} in degrees, or null if there is no position.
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

    Rectangle {
        anchors.fill: parent
        color: "transparent"

        Column {
            anchors.fill: parent
            anchors.margins: 14 * page.uiScale
            spacing: 8 * page.uiScale

            PageTitle {
                id: pageTitle
                width: parent.width
                uiScale: page.uiScale
                colIce: page.colIce
                colGold: page.colGold
                text: "GPS skyplot — UBX NAV-SVINFO"
            }

            Canvas {
                id: sky
                width: parent.width
                height: parent.height - pageTitle.height - legend.height - meta.height - 3 * (8 * page.uiScale)
                property var sats: gpsdoModel.satellites
                property var devTrack: gpsdoModel.positionDeviationTrack

                onPaint: {
                    var ctx = getContext("2d")
                    var W = width, H = height
                    ctx.clearRect(0, 0, W, H)
                    var cx = W / 2, cy = H / 2
                    var R = Math.min(W, H) / 2 - 18 * page.uiScale

                    function polar(el, az) {
                        var rad = R * (1 - el / 90)
                        var a = (az - 90) * Math.PI / 180
                        return [cx + rad * Math.cos(a), cy + rad * Math.sin(a)]
                    }

                    ctx.strokeStyle = page.colBorder
                    ctx.lineWidth = 1.5 * page.uiScale
                    ;[0, 30, 60, 90].forEach(function (elev) {
                        var rad = R * (1 - elev / 90)
                        ctx.beginPath(); ctx.arc(cx, cy, rad, 0, 2 * Math.PI); ctx.stroke()
                    })

                    // Hardcoded instead of page.colInkDim: Canvas fillStyle
                    // needs a literal color string, can't bind to a QML
                    // property — kept in sync with main.qml's colInkDim by
                    // hand (lightened 12-12-2026, was #7d8296).
                    ctx.fillStyle = "#a8aec2"
                    ctx.font = "bold " + (15 * page.uiScale) + "px sans-serif"
                    ctx.textAlign = "center"
                    var dirs = ["N", "E", "S", "W"]
                    for (var i = 0; i < 4; i++) {
                        var p = polar(-10, i * 90)
                        ctx.fillText(dirs[i], p[0], p[1] + 4 * page.uiScale)
                    }

                    // --- position-deviation track (green), added on request 12-10-2026 --
                    // Reuses the same circles/center point as the elevation
                    // rings above. The most recently received point (from
                    // gpsdoModel.positionDeviationTrack, see GpsdoModel.cpp
                    // for the ECEF->local-East/North conversion) is always
                    // in the center, with older points shifting around it
                    // each time.
                    //
                    // Fixed ring distances (12-12-2026, replacing the
                    // original auto-scaling at Wilfred's request):
                    // 0.5m/1m/1.5m for the inner/middle/outer ring. The
                    // auto-scaled version always stretched the rings to fit
                    // the current spread, so a bad fix and a good fix looked
                    // the same size on screen -- with a fixed scale you
                    // instead watch the track visibly shrink inward (and
                    // eventually sit inside the 0.5m ring) as Survey-In
                    // accuracy improves. Points beyond 1.5m simply land
                    // outside the outer ring instead of being auto-fitted.
                    var track = sky.devTrack || []
                    if (track.length > 0) {
                        var kRingDistancesM = [0.5, 1.0, 1.5]
                        var kRingScaleM = kRingDistancesM[kRingDistancesM.length - 1]

                        function devPixel(e, n) {
                            var scale = R / kRingScaleM
                            return [cx + e * scale, cy - n * scale]
                        }
                        function fmtDist(m) {
                            return m < 1 ? (m * 100).toFixed(0) + "cm" : m.toFixed(2) + "m"
                        }

                        // Labels at the same 3 non-zero elevation circles,
                        // now showing the fixed ring distance instead of a
                        // scale-dependent one.
                        ctx.fillStyle = "#6fcf6f"
                        ctx.font = (9 * page.uiScale) + "px monospace"
                        ctx.textAlign = "left"
                        ;[1 / 3, 2 / 3, 1].forEach(function (frac, idx) {
                            var rad = R * frac
                            var lx = cx + rad * Math.cos(Math.PI * 1.25)
                            var ly = cy + rad * Math.sin(Math.PI * 1.25)
                            ctx.fillText(fmtDist(kRingDistancesM[idx]), lx + 2 * page.uiScale, ly)
                        })

                        ctx.lineWidth = 1.2 * page.uiScale
                        ctx.strokeStyle = "rgba(111,207,111,0.5)"
                        ctx.beginPath()
                        for (var ti = 0; ti < track.length; ti++) {
                            var tp = devPixel(track[ti].e, track[ti].n)
                            if (ti === 0) ctx.moveTo(tp[0], tp[1]); else ctx.lineTo(tp[0], tp[1])
                        }
                        ctx.stroke()

                        for (var tj = 0; tj < track.length; tj++) {
                            var pp = devPixel(track[tj].e, track[tj].n)
                            var alpha = 0.25 + 0.75 * (tj / Math.max(1, track.length - 1))
                            ctx.beginPath()
                            ctx.arc(pp[0], pp[1], 2.2 * page.uiScale, 0, 2 * Math.PI)
                            ctx.fillStyle = "rgba(111,207,111," + alpha + ")"
                            ctx.fill()
                        }

                        // The reference point (= the newest point) is, by
                        // definition, always at (cx,cy) -- explicitly marked.
                        ctx.beginPath()
                        ctx.arc(cx, cy, 3.5 * page.uiScale, 0, 2 * Math.PI)
                        ctx.fillStyle = "#aef5ae"
                        ctx.fill()
                        ctx.strokeStyle = "#000000"
                        ctx.lineWidth = 1
                        ctx.stroke()
                    }

                    // --- constellations: "star, line, star" -----------------
                    // Only drawn once we have a real position (NAV-
                    // POSLLH) — without an observer position, Alt/Az can't
                    // be computed correctly, and it's better to show
                    // nothing than something made up.
                    if (page.hasPos) {
                        var jd = page.julianDate(page.now)
                        var pos = {}
                        for (var name in page.starCatalog) {
                            var s = page.starCatalog[name]
                            var aa = page.altAzFor(s[0], s[1], jd)
                            if (aa.alt > 0) pos[name] = aa
                        }

                        ctx.strokeStyle = "rgba(210,220,255,0.55)"
                        ctx.lineWidth = 1.3 * page.uiScale
                        for (var c = 0; c < page.constellationLines.length; c++) {
                            var segs = page.constellationLines[c]
                            for (var l = 0; l < segs.length; l++) {
                                var a1 = pos[segs[l][0]], a2 = pos[segs[l][1]]
                                if (!a1 || !a2) continue
                                var p1 = polar(a1.alt, a1.az), p2 = polar(a2.alt, a2.az)
                                ctx.beginPath(); ctx.moveTo(p1[0], p1[1]); ctx.lineTo(p2[0], p2[1]); ctx.stroke()
                            }
                        }

                        for (var starName in pos) {
                            var mag = page.starCatalog[starName][2]
                            var sp = polar(pos[starName].alt, pos[starName].az)
                            var sr = Math.max(1.1, (3.0 - mag * 0.35)) * page.uiScale
                            ctx.beginPath()
                            ctx.arc(sp[0], sp[1], sr, 0, 2 * Math.PI)
                            ctx.fillStyle = "rgba(255,255,255,0.98)"
                            ctx.fill()
                            // Small glow around it — makes the bright stars
                            // easier to pick out among the satellite dots.
                            ctx.beginPath()
                            ctx.arc(sp[0], sp[1], sr * 2.2, 0, 2 * Math.PI)
                            ctx.fillStyle = "rgba(210,225,255,0.18)"
                            ctx.fill()
                        }
                    }

                    var sats = sky.sats || []
                    for (var s2 = 0; s2 < sats.length; s2++) {
                        var sat = sats[s2]
                        var satPos = polar(sat.elevationDeg, sat.azimuthDeg)
                        var r = (7 + (sat.cno / 50) * 6) * page.uiScale
                        ctx.beginPath()
                        ctx.arc(satPos[0], satPos[1], r, 0, 2 * Math.PI)
                        // Active in the fix (usedInFix) -> bright yellow,
                        // instead of the normal CN0 signal-strength color —
                        // so it's visible at a glance which sats actually
                        // count, regardless of how strong their signal is.
                        ctx.fillStyle = sat.usedInFix ? "#ffe600" : page.cn0Color(sat.cno)
                        ctx.fill()
                        ctx.strokeStyle = "#000000"
                        ctx.lineWidth = 1.5
                        ctx.stroke()

                        ctx.fillStyle = "#ffffff"
                        ctx.strokeStyle = "#000000"
                        ctx.lineWidth = 2
                        ctx.font = "bold " + (9 * page.uiScale) + "px sans-serif"
                        ctx.textAlign = "center"
                        ctx.strokeText(String(sat.svid), satPos[0], satPos[1] + 3 * page.uiScale)
                        ctx.fillText(String(sat.svid), satPos[0], satPos[1] + 3 * page.uiScale)
                    }
                }

                onSatsChanged: requestPaint()
                onDevTrackChanged: requestPaint()
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                Connections {
                    target: page
                    function onNowChanged() { sky.requestPaint() }
                    function onHasPosChanged() { sky.requestPaint() }
                    function onObsLatChanged() { sky.requestPaint() }
                    function onObsLonChanged() { sky.requestPaint() }
                }

                // Accuracy in the top-right, in the (empty) corner of the
                // polar plot, added on request 12-10-2026 — same text size
                // as "GPSDOMONITOR" in the main header (main.qml), so this
                // is also readable at a glance from a distance.
                Text {
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.margins: 4 * page.uiScale
                    text: gpsdoModel.surveyInAccuracyText
                    color: page.colIce
                    font.pixelSize: 22 * page.uiScale
                    font.bold: true
                    font.letterSpacing: 1 * page.uiScale
                    z: 10
                }
            }

            Row {
                id: legend
                width: parent.width
                height: 16 * page.uiScale
                spacing: 8 * page.uiScale

                Text {
                    text: "weak"
                    color: page.colInkDim
                    font.pixelSize: 12 * page.uiScale
                    anchors.verticalCenter: parent.verticalCenter
                }
                Rectangle {
                    width: parent.width - 100 * page.uiScale
                    height: 7 * page.uiScale
                    anchors.verticalCenter: parent.verticalCenter
                    radius: height / 2
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0.0; color: "#221b02" }
                        GradientStop { position: 0.3; color: "#4a3c05" }
                        GradientStop { position: 0.55; color: "#7a640a" }
                        GradientStop { position: 0.8; color: "#c9a812" }
                        GradientStop { position: 1.0; color: "#ffe600" }
                    }
                }
                Text {
                    text: "strong (CN0)"
                    color: page.colInkDim
                    font.pixelSize: 12 * page.uiScale
                    anchors.verticalCenter: parent.verticalCenter
                }
            }

            Row {
                id: meta
                width: parent.width
                height: 16 * page.uiScale

                Text {
                    width: parent.width / 2
                    text: gpsdoModel.satsVisible + " satellites in view"
                    color: page.colInkDim
                    font.pixelSize: 14 * page.uiScale
                    font.family: "monospace"
                }
                Text {
                    width: parent.width / 2
                    horizontalAlignment: Text.AlignRight
                    text: gpsdoModel.satsUsed + " used in fix"
                    color: page.colInkDim
                    font.pixelSize: 14 * page.uiScale
                    font.family: "monospace"
                }
            }
        }
    }
}
