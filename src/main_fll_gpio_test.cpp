// main_fll_gpio_test.cpp
//
// Losstaand hardware-testprogramma voor de GEPLANDE FLL-software-seriële
// link op de 40-pins header (zie PROJECT_NOTES.md "Future plans"): GPIO5 =
// Pi-TX -> PIC-RX, GPIO6 = Pi-RX <- PIC-TX, 4800 baud 8N1. Bit-bang-seriëel
// rechtstreeks via pigpio (gpioWaveAddSerial voor TX, gpioSerialReadOpen/
// gpioSerialRead voor RX) — geen Qt-afhankelijkheid, puur om de link te
// verifiëren vóór dit ooit een echte driver in gpsdo_app wordt. Niet bedoeld
// om permanent te blijven, net als het --screenshot-dir-stuk in main.cpp.
//
// Gebruik (root nodig, zelfde reden als de andere pigpio-drivers):
//   sudo ./gpsdo_fll_gpio_test --send "V\r\n" --listen-s 20

#include <pigpio.h>

#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <cstring>
#include <string>
#include <unistd.h>

namespace {
volatile bool g_stop = false;
void onSignal(int) { g_stop = true; }

// Simpele \r \n \t \\ -ontsnapping, zodat --send "V\r\n" op de command line
// werkt zonder dat de shell dat zelf al moet interpreteren.
std::string unescape(const std::string &in) {
    std::string out;
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '\\' && i + 1 < in.size()) {
            const char c = in[++i];
            if (c == 'r') out += '\r';
            else if (c == 'n') out += '\n';
            else if (c == 't') out += '\t';
            else if (c == '\\') out += '\\';
            else out += c;
        } else {
            out += in[i];
        }
    }
    return out;
}

void printByte(unsigned char c) {
    if (c == '\r') std::printf("\\r");
    else if (c == '\n') std::printf("\\n\n           ");
    else if (c >= 32 && c < 127) std::printf("%c", c);
    else std::printf("\\x%02x", c);
}
} // namespace

int main(int argc, char *argv[]) {
    int txGpio = 5;
    int rxGpio = 6;
    int baud = 4800;
    std::string sendStr;
    int listenSeconds = 20;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto nextArg = [&]() -> std::string {
            return (i + 1 < argc) ? argv[++i] : std::string();
        };
        if (arg == "--tx-gpio") txGpio = std::atoi(nextArg().c_str());
        else if (arg == "--rx-gpio") rxGpio = std::atoi(nextArg().c_str());
        else if (arg == "--baud") baud = std::atoi(nextArg().c_str());
        else if (arg == "--send") sendStr = unescape(nextArg());
        else if (arg == "--listen-s") listenSeconds = std::atoi(nextArg().c_str());
        else if (arg == "--help" || arg == "-h") {
            std::printf(
                "Gebruik: %s [--tx-gpio N] [--rx-gpio N] [--baud N] "
                "[--send \"tekst\"] [--listen-s N]\n"
                "  Defaults: tx-gpio=5 rx-gpio=6 baud=4800 listen-s=20, "
                "geen --send = alleen luisteren.\n",
                argv[0]);
            return 0;
        }
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    if (gpioInitialise() < 0) {
        std::fprintf(stderr,
            "pigpio-initialisatie faalde — draait dit als root, en staat de "
            "pigpiod-daemon (indien geinstalleerd) uit?\n");
        return 1;
    }

    if (gpioSerialReadOpen(static_cast<unsigned>(rxGpio), static_cast<unsigned>(baud), 8) < 0) {
        std::fprintf(stderr, "kon geen bit-bang serial-read openen op GPIO %d\n", rxGpio);
        gpioTerminate();
        return 1;
    }
    std::printf("RX geopend op GPIO%d @ %d baud 8N1.\n", rxGpio, baud);

    if (!sendStr.empty()) {
        // gpioWaveAddSerial/gpioWaveTxSend sturen de pin via DMA aan, maar
        // zetten de GPIO zelf niet in output-mode -- zonder dit blijft de
        // pin elektrisch input/high-Z en gebeurt er niets op de fysieke pin,
        // ook al rapporteert pigpio verder geen fouten.
        gpioSetMode(static_cast<unsigned>(txGpio), PI_OUTPUT);
        gpioWaveClear();
        const int added = gpioWaveAddSerial(
            static_cast<unsigned>(txGpio), static_cast<unsigned>(baud), 8, 2, 0,
            static_cast<unsigned>(sendStr.size()), const_cast<char *>(sendStr.data()));
        if (added < 0) {
            std::fprintf(stderr, "gpioWaveAddSerial faalde (%d)\n", added);
        } else {
            const int waveId = gpioWaveCreate();
            if (waveId < 0) {
                std::fprintf(stderr, "gpioWaveCreate faalde (%d)\n", waveId);
            } else {
                std::printf("Verstuur %zu bytes op GPIO%d: ", sendStr.size(), txGpio);
                for (unsigned char c : sendStr)
                    printByte(c);
                std::printf("\n");
                gpioWaveTxSend(static_cast<unsigned>(waveId), PI_WAVE_MODE_ONE_SHOT);
                while (gpioWaveTxBusy())
                    usleep(1000);
                gpioWaveDelete(static_cast<unsigned>(waveId));
            }
        }
    }

    std::printf("Luister %ds op GPIO%d (Ctrl+C om eerder te stoppen)...\n", listenSeconds, rxGpio);
    char buf[512];
    for (int elapsed = 0; elapsed < listenSeconds && !g_stop; ++elapsed) {
        usleep(1000 * 1000);
        const int n = gpioSerialRead(static_cast<unsigned>(rxGpio), buf, sizeof(buf));
        if (n > 0) {
            std::printf("[+%ds] %d bytes: ", elapsed + 1, n);
            for (int i = 0; i < n; ++i)
                printByte(static_cast<unsigned char>(buf[i]));
            std::printf("\n");
        } else if (n < 0) {
            std::fprintf(stderr, "gpioSerialRead-fout: %d\n", n);
        }
    }

    gpioSerialReadClose(static_cast<unsigned>(rxGpio));
    gpioTerminate();
    return 0;
}
