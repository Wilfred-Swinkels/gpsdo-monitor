// main_fll_gpio_test.cpp
//
// Standalone hardware test program for the PLANNED FLL software-serial
// link on the 40-pin header (see PROJECT_NOTES.md "Future plans"): GPIO5 =
// Pi TX -> PIC RX, GPIO6 = Pi RX <- PIC TX, 4800 baud 8N1. Bit-bang serial
// directly via pigpio (gpioWaveAddSerial for TX, gpioSerialReadOpen/
// gpioSerialRead for RX) — no Qt dependency, purely to verify the link
// before this ever becomes a real driver in gpsdo_app. Not meant to stay
// around permanently, same as the --screenshot-dir bit in main.cpp.
//
// Usage (needs root, same reason as the other pigpio drivers):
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

// Simple \r \n \t \\ unescaping, so --send "V\r\n" works on the command
// line without the shell having to interpret it itself first.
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
                "Usage: %s [--tx-gpio N] [--rx-gpio N] [--baud N] "
                "[--send \"text\"] [--listen-s N]\n"
                "  Defaults: tx-gpio=5 rx-gpio=6 baud=4800 listen-s=20, "
                "no --send = listen only.\n",
                argv[0]);
            return 0;
        }
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    if (gpioInitialise() < 0) {
        std::fprintf(stderr,
            "pigpio initialization failed — is this running as root, and is the "
            "pigpiod daemon (if installed) disabled?\n");
        return 1;
    }

    if (gpioSerialReadOpen(static_cast<unsigned>(rxGpio), static_cast<unsigned>(baud), 8) < 0) {
        std::fprintf(stderr, "could not open bit-bang serial read on GPIO %d\n", rxGpio);
        gpioTerminate();
        return 1;
    }
    std::printf("RX opened on GPIO%d @ %d baud 8N1.\n", rxGpio, baud);

    if (!sendStr.empty()) {
        // gpioWaveAddSerial/gpioWaveTxSend drive the pin via DMA, but do
        // not themselves put the GPIO into output mode -- without this
        // the pin stays electrically input/high-Z and nothing happens on
        // the physical pin, even though pigpio otherwise reports no errors.
        gpioSetMode(static_cast<unsigned>(txGpio), PI_OUTPUT);
        gpioWaveClear();
        const int added = gpioWaveAddSerial(
            static_cast<unsigned>(txGpio), static_cast<unsigned>(baud), 8, 2, 0,
            static_cast<unsigned>(sendStr.size()), const_cast<char *>(sendStr.data()));
        if (added < 0) {
            std::fprintf(stderr, "gpioWaveAddSerial failed (%d)\n", added);
        } else {
            const int waveId = gpioWaveCreate();
            if (waveId < 0) {
                std::fprintf(stderr, "gpioWaveCreate failed (%d)\n", waveId);
            } else {
                std::printf("Sending %zu bytes on GPIO%d: ", sendStr.size(), txGpio);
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

    std::printf("Listening %ds on GPIO%d (Ctrl+C to stop early)...\n", listenSeconds, rxGpio);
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
            std::fprintf(stderr, "gpioSerialRead error: %d\n", n);
        }
    }

    gpioSerialReadClose(static_cast<unsigned>(rxGpio));
    gpioTerminate();
    return 0;
}
