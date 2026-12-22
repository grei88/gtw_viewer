/**
 * @file pixelformat.cpp
 * @brief Tabelle der darstellbaren Pixelformate.
 */
#include "pixelformat.h"

namespace {

using enum Packing;
using enum Colors;

constexpr PixelFormat formats[] = {
    {0x01080001, "Mono8", bytes8, 8, mono},
    {0x01100003, "Mono10", bytes16, 10, mono},
    {0x01100005, "Mono12", bytes16, 12, mono},
    {0x01100025, "Mono14", bytes16, 14, mono},
    {0x01100007, "Mono16", bytes16, 16, mono},
    {0x010C0004, "Mono10Packed", gev10, 10, mono},
    {0x010C0006, "Mono12Packed", gev12, 12, mono},
    {0x010A0046, "Mono10p", lsb10, 10, mono},
    {0x010C0047, "Mono12p", lsb12, 12, mono},

    {0x01080008, "BayerGR8", bytes8, 8, bayer, 1, 0},
    {0x01080009, "BayerRG8", bytes8, 8, bayer, 0, 0},
    {0x0108000A, "BayerGB8", bytes8, 8, bayer, 0, 1},
    {0x0108000B, "BayerBG8", bytes8, 8, bayer, 1, 1},
    {0x0110000C, "BayerGR10", bytes16, 10, bayer, 1, 0},
    {0x0110000D, "BayerRG10", bytes16, 10, bayer, 0, 0},
    {0x0110000E, "BayerGB10", bytes16, 10, bayer, 0, 1},
    {0x0110000F, "BayerBG10", bytes16, 10, bayer, 1, 1},
    {0x01100010, "BayerGR12", bytes16, 12, bayer, 1, 0},
    {0x01100011, "BayerRG12", bytes16, 12, bayer, 0, 0},
    {0x01100012, "BayerGB12", bytes16, 12, bayer, 0, 1},
    {0x01100013, "BayerBG12", bytes16, 12, bayer, 1, 1},
    {0x0110002E, "BayerGR16", bytes16, 16, bayer, 1, 0},
    {0x0110002F, "BayerRG16", bytes16, 16, bayer, 0, 0},
    {0x01100030, "BayerGB16", bytes16, 16, bayer, 0, 1},
    {0x01100031, "BayerBG16", bytes16, 16, bayer, 1, 1},
    {0x010C0026, "BayerGR10Packed", gev10, 10, bayer, 1, 0},
    {0x010C0027, "BayerRG10Packed", gev10, 10, bayer, 0, 0},
    {0x010C0028, "BayerGB10Packed", gev10, 10, bayer, 0, 1},
    {0x010C0029, "BayerBG10Packed", gev10, 10, bayer, 1, 1},
    {0x010C002A, "BayerGR12Packed", gev12, 12, bayer, 1, 0},
    {0x010C002B, "BayerRG12Packed", gev12, 12, bayer, 0, 0},
    {0x010C002C, "BayerGB12Packed", gev12, 12, bayer, 0, 1},
    {0x010C002D, "BayerBG12Packed", gev12, 12, bayer, 1, 1},
    {0x010A0056, "BayerGR10p", lsb10, 10, bayer, 1, 0},
    {0x010A0058, "BayerRG10p", lsb10, 10, bayer, 0, 0},
    {0x010A0054, "BayerGB10p", lsb10, 10, bayer, 0, 1},
    {0x010A0052, "BayerBG10p", lsb10, 10, bayer, 1, 1},
    {0x010C0057, "BayerGR12p", lsb12, 12, bayer, 1, 0},
    {0x010C0059, "BayerRG12p", lsb12, 12, bayer, 0, 0},
    {0x010C0055, "BayerGB12p", lsb12, 12, bayer, 0, 1},
    {0x010C0053, "BayerBG12p", lsb12, 12, bayer, 1, 1},

    {0x02180014, "RGB8", bytes8, 8, rgb, 0, 0, 3},
    {0x02180015, "BGR8", bytes8, 8, rgb, 2, 0, 3},
};

}

const PixelFormat* findPixelFormat(uint32_t code) {
    for (const PixelFormat& f : formats)
        if (f.code == code) return &f;
    return nullptr;
}

const PixelFormat* findPixelFormat(std::string_view name) {
    for (const PixelFormat& f : formats)
        if (f.name == name) return &f;
    return nullptr;
}
