// The production MenuOnOtherWindow, driven as MenuOverlayDx::Present drives it.
static bool PresentOn(HWND window)
{
    if (MenuOnOtherWindow(window))
        return false;
    _lastMenuPresent = std::chrono::steady_clock::now();
    MenuOverlayBase::handle = window;
    return true;
}

static void SilentFor(std::chrono::milliseconds time) { _lastMenuPresent -= time; }

static void CheckMenuWindows()
{
    using namespace std::chrono_literals;
    constexpr HWND game = 10, side = 20, child = 30;
    auto& state = State::Instance();
    int swapchain = 0;

    const auto reset = [&](HWND owner)
    {
        liveWindows = { game, side, child };
        parentOf.clear();
        state.currentFGSwapchain = nullptr;
        FGHooks::_hwnd = 0;
        MenuOverlayBase::handle = 0;
        assert(PresentOn(owner));
    };

    // Two unrelated windows: the first keeps the menu while it presents, and refused presents do not renew it
    reset(game);
    for (int frame = 0; frame < 300; frame++)
    {
        assert(PresentOn(game));
        assert(!PresentOn(side));
        assert(MenuOverlayBase::handle == game);
    }
    SilentFor(900ms);
    assert(!PresentOn(side));
    SilentFor(100ms);
    assert(PresentOn(side));
    assert(!PresentOn(game));

    // A destroyed owner hands over at once
    reset(game);
    liveWindows.erase(game);
    assert(PresentOn(side));

    // The parent takes the menu from its child although the child still presents, and never gives it back
    reset(child);
    parentOf[child] = game;
    assert(PresentOn(game));
    assert(!PresentOn(child));
    SilentFor(5s);
    assert(!PresentOn(child));

    // Frame generation's window takes it from a side window that presented first, and keeps it
    reset(side);
    state.currentFGSwapchain = &swapchain;
    FGHooks::_hwnd = game;
    assert(PresentOn(game));
    assert(!PresentOn(side));
    SilentFor(1s);
    assert(PresentOn(side)); // it stopped presenting

    // Inside its parent as well: they must not take it from each other on every frame
    reset(game);
    parentOf[child] = game;
    state.currentFGSwapchain = &swapchain;
    FGHooks::_hwnd = child;
    assert(PresentOn(child));
    for (int frame = 0; frame < 10; frame++)
    {
        assert(!PresentOn(game));
        assert(PresentOn(child));
    }

    // FG swapchain without a known window: the FG rule stands down, the lease decides
    reset(game);
    state.currentFGSwapchain = &swapchain;
    assert(!PresentOn(side));
    reset(game);
}
