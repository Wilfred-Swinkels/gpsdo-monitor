# External references

The files listed below are **not** in git (too large and/or third-party
copyright — see `.gitignore`) but are present locally in this folder. This
file only contains the download sources, for anyone who cloned this
folder without the local copies. File sizes have been verified against the
local copy where possible; small differences usually mean a different
scan/revision of the same document, not a different document.

## VE2ZAZ GPS Std FLL controller

- `GPS_Std_UserMan_v1.1.pdf` — [VE2ZAZ GPS_Std_UserMan_v1.1.pdf](https://ve2zaz.net/GPS_Std/Downloads/GPS_Std_UserMan_v1.1.pdf)
- `GPS_Std_v4.zip` (firmware source + Intel HEX, PIC18F2220) — [VE2ZAZ GPS_Std_v4.zip](https://ve2zaz.net/GPS_Std/Downloads/GPS_Std_v4.zip)
- `GPS_Std_MonTrol_v4_Setup.exe` (Windows monitor/control tool) — [VE2ZAZ GPS_Std_MonTrol_v4_Setup.exe](https://ve2zaz.net/GPS_Std/Downloads/GPS_Std_MonTrol_v4_Setup.exe)
- `GPSDO_VE2ZAZ_YO4HFU.pdf` (PCB schematic, YO4HFU's rebuild of the VE2ZAZ design) — [qsl.net/yo4hfu](https://www.qsl.net/yo4hfu/Files/GPSDO_VE2ZAZ/GPSDO_VE2ZAZ_YO4HFU.pdf)

## Efratom LPRO-101 rubidium oscillator

- `LPRO-101.pdf` (User's Guide and Integration Guidelines, exact file size
  verified) — [ham-radio.com](http://www.ham-radio.com/sbms/LPRO-101.pdf)
- `Efratom_LPRO_101_Repair_Guide.pdf` (F. de Vries, PE1FBO) — [archive.org](https://archive.org/details/efratom-lpro-101-repair-guide)
- `Efratom_LPRO_Repair_Guide.pdf` (same guide, rev. 7, Jan. 2011) — [blemings.org](http://blemings.org/hugh/time-nuts/EFRATOM-LPRO-repair-guide-F-de-Vries-rev7-jan2011.pdf)
- `efratom_model_frs_lamp_assembly_repair.pdf` — [ko4bb.com](http://www.ko4bb.com/getsimple/index.php?id=download&file=02_GPS_Timing/Efratom/Efratom_FRS_Lamp_assembly_repair.pdf)
- `Multi-Cause Degradation Path Model A Case Study on Rubidium Lamp.pdf`
  (Quan & Kvam, *Quality and Reliability Engineering International* 27(3),
  2011) — [scholarship.richmond.edu](https://scholarship.richmond.edu/cgi/viewcontent.cgi?article=1223&context=mathcs-faculty-publications)

## u-blox (5th-generation protocol, LEA-5T era)

- `u-blox5_protocol_specifications.pdf` (GPS.G5-X-07036) — [courses.cs.tau.ac.il mirror](<https://courses.cs.tau.ac.il/0368-4166/projects/fall2011/gps_tracker/files/u-blox5_Protocol_Specifications(GPS.G5-X-07036).pdf>)
- `u_blox_5_NMEA_UBX_Protocol_Specification.pdf` (GPS.G5-X-07036-E, Dec.
  2008) — [academia.edu mirror](https://www.academia.edu/8162037/u_blox_5_NMEA_UBX_Protocol_Specification_u_blox_5_GNSS_Receiver_Public_Release)
  (free account required to download)

## TSic 506F

- `TSIC.PDF` — [IST AG official datasheet](https://www.ist-ag.com/sites/default/files/downloads/DTTSic50x_E.pdf)
  (more recent revision than the local copy — different file size, same
  sensor/content)

## GPSDO-RTK-RASPI-hat (KiCad project, `electronics/GPSDO-RTK-RASPI-hat/`)

The `documentation/` subfolder of the KiCad project (kept locally, not in
git) holds datasheets/reference files for parts used on the HAT:

- `stm32f103c8-3.pdf` (STM32F103C8 datasheet) — [st.com](https://www.st.com/resource/en/datasheet/stm32f103c8.pdf)
- `cd00167594-stm32-microcontroller-system-memory-boot-mode-stmicroelectronics.pdf`
  (AN2606, STM32 system memory boot mode) — [st.com](https://www.st.com/resource/en/application_note/cd00167594-stm32-microcontroler-system-memory%20-Boot-mode-stmicroelectronics.pdf)
- `GPS_VE2ZAZ_YO4HFU_rev1.2.lay6.kicad_pcb` and `PCB_VE2ZAZ_YO4HFU_rev1.2.zip`
  (YO4HFU's reference PCB for the VE2ZAZ design, the `.kicad_pcb` is
  extracted from the zip) — [qsl.net/yo4hfu](https://www.qsl.net/yo4hfu/Files/GPSDO_VE2ZAZ/PCB_VE2ZAZ_YO4HFU_rev1.2.zip)

## Not found — stays as a real file in git

- `DP0501 RTK GNSS.pdf` (Drotek NEO-M8P module) — no stable public download
  link found (not in Drotek's own
  [datasheets repo](https://github.com/drotek/datasheets), only newer
  F9P modules). This file therefore just stays tracked in git.

## Not found — no public link, kept local-only (not in git, not redistributed)

- `electronics/GPSDO-RTK-RASPI-hat/documentation/DS-0003C.ND Series.pdf`
  (a connector datasheet used on the HAT) — no stable public source
  identified. Unlike `DP0501 RTK GNSS.pdf` above, this one is excluded
  from git per Wilfred's instruction to route all electronics-folder
  third-party documentation through this file rather than committing it.
  Ask Wilfred for the part number/source if this is needed again.
