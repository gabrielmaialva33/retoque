#pragma once

// The driver core's Shutdown1 exports take a writable remaining-instance count after the device. Public SDK,
// replacement-feature and NR runtime ABIs are deliberately not routed through this helper.
// From ShyVortex/OptiScaler-NR-PreSR-MFG e7c429b7, from wilsjo2 7cd3e6c4 (GPL-3.0).
namespace NgxDriverShutdown
{
template <typename Fn, typename Device> auto Call(Fn shutdown1, Device device, unsigned int& remaining)
{
    remaining = 0;
    return shutdown1(device, &remaining);
}
} // namespace NgxDriverShutdown
