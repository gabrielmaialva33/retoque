#pragma once
// Host fake: the production header is Windows-only; only the overlay gate is used here.
struct Config
{
    struct
    {
        bool value_or_default() const { return true; }
    } OverlayMenu;

    static Config* Instance()
    {
        static Config config;
        return &config;
    }
};
