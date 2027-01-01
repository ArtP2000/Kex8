#define COBJMACROS
#include <vkd3d_windows.h>
#include <vkd3d_d3d12.h>
#include <vkd3d_dxgi1_2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check(HRESULT hr, const char *operation)
{
    if (FAILED(hr)) {
        fprintf(stderr, "%s returned %#lx\n", operation, (unsigned long)hr);
        exit(EXIT_FAILURE);
    }
}

#define CHECK(call) check((call), #call)

static void present(IDXGIFactory2 *factory, ID3D12Device *device, ID3D12CommandQueue *queue, DXGI_FORMAT format)
{
    HWND window = CreateWindowExW(0, L"Static", L"Kex8 VKD3D smoke test", WS_POPUP,
        0, 0, 64, 64, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!window)
        exit(EXIT_FAILURE);

    DXGI_SWAP_CHAIN_DESC1 swap_desc = {
        .Width = 64, .Height = 64, .Format = format,
        .SampleDesc = {1, 0}, .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT,
        .BufferCount = 2, .Scaling = DXGI_SCALING_STRETCH, .SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD,
    };
    IDXGISwapChain1 *swapchain;
    CHECK(IDXGIFactory2_CreateSwapChainForHwnd(factory, (IUnknown *)queue, window, &swap_desc,
        NULL, NULL, &swapchain));

    ID3D12CommandAllocator *allocator;
    ID3D12GraphicsCommandList *list;
    ID3D12DescriptorHeap *heap;
    const D3D12_DESCRIPTOR_HEAP_DESC heap_desc = {.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV, .NumDescriptors = 1};
    D3D12_CPU_DESCRIPTOR_HANDLE rtv;
    CHECK(ID3D12Device_CreateDescriptorHeap(device, &heap_desc, &IID_ID3D12DescriptorHeap, (void **)&heap));
    heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &rtv);
    CHECK(ID3D12Device_CreateCommandAllocator(device, D3D12_COMMAND_LIST_TYPE_DIRECT,
        &IID_ID3D12CommandAllocator, (void **)&allocator));
    CHECK(ID3D12Device_CreateCommandList(device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, NULL,
        &IID_ID3D12GraphicsCommandList, (void **)&list));
    CHECK(ID3D12GraphicsCommandList_Close(list));

    for (UINT frame = 0; frame < 4; ++frame) {
        ID3D12Resource *buffer;
        if (frame == 2)
            CHECK(IDXGISwapChain1_ResizeBuffers(swapchain, 0, 48, 48, DXGI_FORMAT_UNKNOWN, 0));
        CHECK(IDXGISwapChain1_GetBuffer(swapchain, frame % 2, &IID_ID3D12Resource, (void **)&buffer));
        if (!frame && IDXGISwapChain1_ResizeBuffers(swapchain, 0, 64, 64, DXGI_FORMAT_UNKNOWN, 0)
                != DXGI_ERROR_INVALID_CALL)
            exit(EXIT_FAILURE);
        CHECK(ID3D12CommandAllocator_Reset(allocator));
        CHECK(ID3D12GraphicsCommandList_Reset(list, allocator, NULL));
        ID3D12Device_CreateRenderTargetView(device, buffer, NULL, rtv);
        D3D12_RESOURCE_BARRIER barrier = {
            .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
            .Transition = {buffer, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET},
        };
        const float color[4] = {0.125f, 0.5f, 0.75f, 1.0f};
        ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &barrier);
        ID3D12GraphicsCommandList_ClearRenderTargetView(list, rtv, color, 0, NULL);
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &barrier);
        CHECK(ID3D12GraphicsCommandList_Close(list));
        ID3D12CommandList *commands[] = {(ID3D12CommandList *)list};
        ID3D12CommandQueue_ExecuteCommandLists(queue, 1, commands);
        HRESULT hr = IDXGISwapChain1_Present(swapchain, 1, 0);
        if (hr != S_OK) {
            fprintf(stderr, "Present returned %#lx\n", (unsigned long)hr);
            exit(EXIT_FAILURE);
        }
        ID3D12Resource_Release(buffer);
    }

    ID3D12DescriptorHeap_Release(heap);
    ID3D12GraphicsCommandList_Release(list);
    ID3D12CommandAllocator_Release(allocator);
    ID3D12Resource *retained;
    CHECK(IDXGISwapChain1_GetBuffer(swapchain, 0, &IID_ID3D12Resource, (void **)&retained));
    IDXGISwapChain1_Release(swapchain);
    ID3D12Resource_Release(retained);
    DestroyWindow(window);
    printf("D3D12 clear, Vulkan present and resize passed for DXGI format %u.\n", format);
}

int wmain(int argc, WCHAR **argv)
{
    WCHAR path[MAX_PATH];
    HMODULE module;
    int option_index = 1;
    if (argc >= 2 && argv[1][0] != L'-') {
        DWORD length = GetFullPathNameW(argv[1], ARRAYSIZE(path), path, NULL);
        if (!length || length >= ARRAYSIZE(path))
            return EXIT_FAILURE;
        module = LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        option_index = 2;
    } else {
        module = LoadLibraryW(L"d3d12.dll");
    }
    if (!module) {
        fprintf(stderr, "Could not load D3D12, Win32 error %lu\n", (unsigned long)GetLastError());
        return EXIT_FAILURE;
    }
    PFN_D3D12_CREATE_DEVICE create_device = (PFN_D3D12_CREATE_DEVICE)GetProcAddress(module, "D3D12CreateDevice");
    if (!create_device)
        return EXIT_FAILURE;
    if (argc > option_index && !wcscmp(argv[option_index], L"--disabled")) {
        ID3D12Device *device = NULL;
        HRESULT hr = create_device(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&device);
        return hr == DXGI_ERROR_UNSUPPORTED && !device ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    typedef HRESULT (WINAPI *create_factory_fn)(REFIID, void **);
    create_factory_fn create_factory = (create_factory_fn)GetProcAddress(module, "CreateDXGIFactory1");
    PFN_D3D12_SERIALIZE_ROOT_SIGNATURE serialize = (PFN_D3D12_SERIALIZE_ROOT_SIGNATURE)
        GetProcAddress(module, "D3D12SerializeRootSignature");
    if (!create_factory || !serialize)
        return EXIT_FAILURE;

    ID3D12Device *device;
    CHECK(create_device(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&device));
    if (create_device(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, NULL) != S_FALSE)
        return EXIT_FAILURE;
    IDXGIFactory1 *factory;
    CHECK(create_factory(&IID_IDXGIFactory1, (void **)&factory));
    IDXGIAdapter1 *adapter;
    for (UINT i = 0; IDXGIFactory1_EnumAdapters1(factory, i, &adapter) == S_OK; ++i) {
        ID3D12Device *explicit_device = NULL;
        HRESULT hr = create_device((IUnknown *)adapter, D3D_FEATURE_LEVEL_11_0,
            &IID_ID3D12Device, (void **)&explicit_device);
        wprintf(L"DXGI adapter %u returned %#lx\n", i, (unsigned long)hr);
        if (SUCCEEDED(hr)) {
            DXGI_ADAPTER_DESC desc;
            LUID luid;
            CHECK(IDXGIAdapter_GetDesc((IDXGIAdapter *)adapter, &desc));
            explicit_device->lpVtbl->GetAdapterLuid(explicit_device, &luid);
            if (luid.LowPart != desc.AdapterLuid.LowPart || luid.HighPart != desc.AdapterLuid.HighPart)
                return EXIT_FAILURE;
            ID3D12Device_Release(explicit_device);
        }
        IUnknown_Release((IUnknown *)adapter);
    }
    IDXGIFactory2 *factory2 = NULL;
    if (argc > option_index && !wcscmp(argv[option_index], L"--present"))
        CHECK(IDXGIFactory1_QueryInterface(factory, &IID_IDXGIFactory2, (void **)&factory2));
    IDXGIFactory1_Release(factory);

    const D3D12_ROOT_SIGNATURE_DESC root_desc = {0};
    ID3DBlob *blob = NULL;
    CHECK(serialize(&root_desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, NULL));
    ID3D12RootSignature *root;
    CHECK(ID3D12Device_CreateRootSignature(device, 0, ID3D10Blob_GetBufferPointer(blob),
        ID3D10Blob_GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&root));
    ID3D12RootSignature_Release(root);
    ID3D10Blob_Release(blob);

    D3D12_COMMAND_QUEUE_DESC queue_desc = {D3D12_COMMAND_LIST_TYPE_DIRECT};
    ID3D12CommandQueue *queue;
    ID3D12CommandAllocator *allocator;
    ID3D12GraphicsCommandList *list;
    CHECK(ID3D12Device_CreateCommandQueue(device, &queue_desc, &IID_ID3D12CommandQueue, (void **)&queue));
    CHECK(ID3D12Device_CreateCommandAllocator(device, queue_desc.Type, &IID_ID3D12CommandAllocator, (void **)&allocator));
    CHECK(ID3D12Device_CreateCommandList(device, 0, queue_desc.Type, allocator, NULL,
        &IID_ID3D12GraphicsCommandList, (void **)&list));

    const unsigned int pattern = 0x10203040;
    D3D12_RESOURCE_DESC buffer_desc = {
        .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
        .Width = sizeof(pattern), .Height = 1, .DepthOrArraySize = 1, .MipLevels = 1,
        .SampleDesc = {1, 0}, .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
    };
    D3D12_HEAP_PROPERTIES heap = {.Type = D3D12_HEAP_TYPE_UPLOAD, .CreationNodeMask = 1, .VisibleNodeMask = 1};
    ID3D12Resource *upload, *readback;
    CHECK(ID3D12Device_CreateCommittedResource(device, &heap, D3D12_HEAP_FLAG_NONE, &buffer_desc,
        D3D12_RESOURCE_STATE_GENERIC_READ, NULL, &IID_ID3D12Resource, (void **)&upload));
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    CHECK(ID3D12Device_CreateCommittedResource(device, &heap, D3D12_HEAP_FLAG_NONE, &buffer_desc,
        D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void **)&readback));
    void *mapped;
    CHECK(ID3D12Resource_Map(upload, 0, NULL, &mapped));
    memcpy(mapped, &pattern, sizeof(pattern));
    ID3D12Resource_Unmap(upload, 0, NULL);
    ID3D12GraphicsCommandList_CopyBufferRegion(list, readback, 0, upload, 0, sizeof(pattern));
    CHECK(ID3D12GraphicsCommandList_Close(list));

    ID3D12Fence *fence;
    CHECK(ID3D12Device_CreateFence(device, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence));
    HANDLE event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!event)
        return EXIT_FAILURE;
    ID3D12CommandList *commands[] = {(ID3D12CommandList *)list};
    ID3D12CommandQueue_ExecuteCommandLists(queue, 1, commands);
    CHECK(ID3D12CommandQueue_Signal(queue, fence, 1));
    CHECK(ID3D12Fence_SetEventOnCompletion(fence, 1, event));
    if (WaitForSingleObject(event, 10000) != WAIT_OBJECT_0) {
        fprintf(stderr, "D3D12 command queue timed out\n");
        return EXIT_FAILURE;
    }
    CHECK(ID3D12Resource_Map(readback, 0, NULL, &mapped));
    int matches = memcmp(mapped, &pattern, sizeof(pattern)) == 0;
    ID3D12Resource_Unmap(readback, 0, NULL);

    CloseHandle(event);
    ID3D12Fence_Release(fence);
    ID3D12GraphicsCommandList_Release(list);
    ID3D12CommandAllocator_Release(allocator);
    ID3D12Resource_Release(readback);
    ID3D12Resource_Release(upload);
    if (factory2) {
        present(factory2, device, queue, DXGI_FORMAT_B8G8R8A8_UNORM);
        present(factory2, device, queue, DXGI_FORMAT_R8G8B8A8_UNORM);
        IDXGIFactory2_Release(factory2);
    }
    ID3D12CommandQueue_Release(queue);
    ID3D12Device_Release(device);
    if (!matches)
        return EXIT_FAILURE;
    wprintf(L"D3D12 root signature, command submission, fence and GPU readback passed.\n");
    return EXIT_SUCCESS;
}
