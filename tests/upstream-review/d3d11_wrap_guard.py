from support import source, function, execute

s = source('OptiScaler/hooks/D3D11_Hooks.cpp')
hook = function(s, 'static HRESULT hkD3D11CreateDeviceAndSwapChain(')
start = hook.index('    WrappedIDXGISwapChain4* wrapped = nullptr;')
end = hook.index('    else if (SUCCEEDED(result) && pSwapChainDesc != nullptr', start)
block = hook[start:end]
assert 'new WrappedIDXGISwapChain4(' in hook, 'the ordinary wrapping path must remain present'

pre = r'''
#include <cassert>
#include <cstdlib>
using HRESULT = int;
constexpr HRESULT S_OK = 0, E_NOINTERFACE = -1, E_FAIL = -2;
#define SUCCEEDED(x) ((x) >= 0)
#define LOG_DEBUG(...) ((void) 0)
#define IID_PPV_ARGS(x) x
struct WrappedIDXGISwapChain4
{
    int releases = 0;
    void Release() { ++releases; }
};
struct Dx11wDx12SC
{
    int releases = 0;
    void Release() { ++releases; }
};
struct IDXGISwapChain
{
    enum class Kind { Raw, Wrapped, Bridge } kind = Kind::Raw;
    WrappedIDXGISwapChain4 wrapped;
    Dx11wDx12SC bridge;
    int wrappedQueries = 0, bridgeQueries = 0;
    HRESULT QueryInterface(WrappedIDXGISwapChain4** out)
    {
        ++wrappedQueries;
        *out = kind == Kind::Wrapped ? &wrapped : nullptr;
        return kind == Kind::Wrapped ? S_OK : E_NOINTERFACE;
    }
    HRESULT QueryInterface(Dx11wDx12SC** out)
    {
        ++bridgeQueries;
        *out = kind == Kind::Bridge ? &bridge : nullptr;
        return kind == Kind::Bridge ? S_OK : E_NOINTERFACE;
    }
};
static int newWrappers = 0;
static void RunCase(IDXGISwapChain::Kind kind, HRESULT result, int expectedNew, int expectedWrappedRelease,
                    int expectedBridgeRelease)
{
    IDXGISwapChain chain;
    chain.kind = kind;
    IDXGISwapChain* raw = &chain;
    IDXGISwapChain** ppSwapChain = &raw;
    newWrappers = 0;
'''
post = r'''
    else if (SUCCEEDED(result))
    {
        ++newWrappers;
    }
    assert(newWrappers == expectedNew);
    assert(chain.wrapped.releases == expectedWrappedRelease);
    assert(chain.bridge.releases == expectedBridgeRelease);
    if (FAILED(result))
        assert(chain.wrappedQueries == 0 && chain.bridgeQueries == 0);
}
#define FAILED(x) ((x) < 0)
int main()
{
    RunCase(IDXGISwapChain::Kind::Raw, S_OK, 1, 0, 0);
    RunCase(IDXGISwapChain::Kind::Wrapped, S_OK, 0, 1, 0);
    RunCase(IDXGISwapChain::Kind::Bridge, S_OK, 0, 0, 1);
    RunCase(IDXGISwapChain::Kind::Raw, E_FAIL, 0, 0, 0);
}
'''
# FAILED is used only by the fixture, after the production block; define it before RunCase.
pre = pre.replace('static int newWrappers = 0;', '#define FAILED(x) ((x) < 0)\nstatic int newWrappers = 0;')
post = post.replace('#define FAILED(x) ((x) < 0)\n', '')
unit = pre + block + post
execute('9-D3D11-existing-wrapper-guard', unit)
assert '#include <with_dx12/dx11_with_dx12_sc.h>' in s

needle = ''' ||
         (*ppSwapChain)->QueryInterface(IID_PPV_ARGS(&dx11wDx12)) == S_OK'''
assert needle in block
mutant = block.replace(needle, '')
try:
    execute('9-D3D11-missing-bridge-guard-mutant', pre + mutant + post)
except SystemExit:
    print('PASS: missing Dx11wDx12SC guard mutant rejected', flush=True)
else:
    raise SystemExit('FAIL: missing Dx11wDx12SC guard mutant survived')
