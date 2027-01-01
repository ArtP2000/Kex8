#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <limits.h>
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

static void require(bool condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "%s\n", message);
        exit(EXIT_FAILURE);
    }
}

static void update_window(DWORD milliseconds)
{
    ULONGLONG start = GetTickCount64();
    do {
        MSG message;
        while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (milliseconds)
            MsgWaitForMultipleObjects(0, NULL, FALSE, 16, QS_ALLINPUT);
    } while (GetTickCount64() - start < milliseconds);
}

static void present(IDXGIFactory2 *factory, ID3D12Device *device, ID3D12CommandQueue *queue,
    DXGI_FORMAT format, DWORD display_time)
{
    const HINSTANCE instance = GetModuleHandleW(NULL);
    const WCHAR name[] = L"Kex8Vkd3dTestWindow";
    WNDCLASSW window_class = {};
    window_class.lpfnWndProc = DefWindowProcW;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(NULL, IDC_ARROW);
    window_class.lpszClassName = name;
    require(RegisterClassW(&window_class) != 0, "Could not register the test window class.");

    HWND window = CreateWindowExW(0, name,
        format == DXGI_FORMAT_B8G8R8A8_UNORM ? L"Kex8 VKD3D test - BGRA" : L"Kex8 VKD3D test - RGBA",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 480, 320, NULL, NULL, instance, NULL);
    require(window != NULL, "Could not create the test window.");
    ShowWindow(window, SW_SHOWNOACTIVATE);
    update_window(0);

    DXGI_SWAP_CHAIN_DESC1 swap_desc = {
        .Format = DXGI_FORMAT_D24_UNORM_S8_UINT,
        .SampleDesc = {1, 0}, .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT,
        .BufferCount = 2, .Scaling = DXGI_SCALING_STRETCH, .SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD,
    };
    IDXGISwapChain1 *swapchain = NULL;
    require(factory->CreateSwapChainForHwnd(queue, window, &swap_desc, NULL, NULL, &swapchain) ==
        DXGI_ERROR_INVALID_CALL && !swapchain, "A depth format must be rejected at swap chain creation.");
    swap_desc.Format = format;
    CHECK(factory->CreateSwapChainForHwnd(queue, window, &swap_desc, NULL, NULL, &swapchain));
    IDXGISwapChain3 *indexed_swapchain;
    CHECK(swapchain->QueryInterface(IID_PPV_ARGS(&indexed_swapchain)));
    CHECK(swapchain->GetDesc1(&swap_desc));

    ID3D12CommandAllocator *allocator;
    ID3D12GraphicsCommandList *list;
    ID3D12DescriptorHeap *heap;
    const D3D12_DESCRIPTOR_HEAP_DESC heap_desc = {.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV, .NumDescriptors = 1};
    D3D12_CPU_DESCRIPTOR_HANDLE rtv;
    CHECK(device->CreateDescriptorHeap(&heap_desc, IID_ID3D12DescriptorHeap, (void **)&heap));
    rtv = heap->GetCPUDescriptorHandleForHeapStart();
    CHECK(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
        IID_ID3D12CommandAllocator, (void **)&allocator));
    CHECK(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, NULL,
        IID_ID3D12GraphicsCommandList, (void **)&list));
    CHECK(list->Close());

    const float colors[][4] = {{0.10f, 0.35f, 0.75f, 1.0f}, {0.10f, 0.65f, 0.40f, 1.0f},
        {0.65f, 0.18f, 0.30f, 1.0f}, {0.45f, 0.25f, 0.70f, 1.0f}};
    for (UINT frame = 0; frame < 4; ++frame) {
        ID3D12Resource *buffer;
        if (frame == 1) {
            const UINT index_before = indexed_swapchain->GetCurrentBackBufferIndex();
            ID3D12Resource *before;
            CHECK(swapchain->GetBuffer(index_before, IID_PPV_ARGS(&before)));
            before->Release();
            require(swapchain->ResizeBuffers(0, 0, 0, DXGI_FORMAT_D24_UNORM_S8_UINT, 0) == DXGI_ERROR_INVALID_CALL,
                "ResizeBuffers must reject a depth format.");
            require(swapchain->ResizeBuffers(0, UINT_MAX, 48, DXGI_FORMAT_UNKNOWN, 0) == DXGI_ERROR_INVALID_CALL,
                "ResizeBuffers must reject an extent beyond the Vulkan device limit.");
            DXGI_SWAP_CHAIN_DESC1 after;
            CHECK(swapchain->GetDesc1(&after));
            require(after.Width == swap_desc.Width && after.Height == swap_desc.Height && after.Format == format,
                "A failed resize changed the swap chain description.");
            CHECK(swapchain->GetBuffer(index_before, IID_PPV_ARGS(&buffer)));
            require(buffer == before && indexed_swapchain->GetCurrentBackBufferIndex() == index_before,
                "A failed resize replaced the current back buffer.");
            buffer->Release();
        }
        if (frame == 2) {
            require(SetWindowPos(window, NULL, 0, 0, 380, 260, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0,
                "Could not resize the test window.");
            update_window(0);
            CHECK(swapchain->ResizeBuffers(3, 0, 0, DXGI_FORMAT_UNKNOWN, 0));
            RECT client;
            require(GetClientRect(window, &client) != 0, "Could not read the client area.");
            DXGI_SWAP_CHAIN_DESC1 resized;
            CHECK(swapchain->GetDesc1(&resized));
            require(resized.BufferCount == 3 && resized.Width == UINT(client.right) && resized.Height == UINT(client.bottom),
                "The resized swap chain has the wrong buffer count or dimensions.");
            CHECK(swapchain->GetBuffer(2, IID_PPV_ARGS(&buffer)));
            buffer->Release();
        }
        CHECK(swapchain->GetBuffer(indexed_swapchain->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&buffer)));
        if (!frame)
            require(swapchain->ResizeBuffers(0, 64, 64, DXGI_FORMAT_UNKNOWN, 0) == DXGI_ERROR_INVALID_CALL,
                "ResizeBuffers accepted a back buffer held by the application.");
        CHECK(allocator->Reset());
        CHECK(list->Reset(allocator, NULL));
        device->CreateRenderTargetView(buffer, NULL, rtv);
        D3D12_RESOURCE_BARRIER barrier = {
            .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
            .Transition = {buffer, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET},
        };
        list->ResourceBarrier(1, &barrier);
        list->ClearRenderTargetView(rtv, colors[frame], 0, NULL);
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        list->ResourceBarrier(1, &barrier);
        CHECK(list->Close());
        ID3D12CommandList *commands[] = {(ID3D12CommandList *)list};
        queue->ExecuteCommandLists(1, commands);
        HRESULT hr = swapchain->Present(1, 0);
        if (hr != S_OK) {
            fprintf(stderr, "Present returned %#lx\n", (unsigned long)hr);
            exit(EXIT_FAILURE);
        }
        buffer->Release();
        update_window(display_time);
    }

    heap->Release();
    list->Release();
    allocator->Release();
    ID3D12Resource *retained;
    CHECK(swapchain->GetBuffer(0, IID_ID3D12Resource, (void **)&retained));
    indexed_swapchain->Release();
    swapchain->Release();
    retained->Release();
    DestroyWindow(window);
    UnregisterClassW(name, instance);
    printf("Clear, Present, rejected resize and window resize passed for DXGI format %u.\n", format);
}

int wmain(int argc, WCHAR **argv)
{
    WCHAR path[MAX_PATH];
    HMODULE module;
    int option_index = 1;
    if (argc == 2 && !wcscmp(argv[1], L"--help")) {
        puts("Kex8Vkd3dTest [KxDx.dll path] [--present | --device-only | --disabled]");
        return EXIT_SUCCESS;
    }
    if (argc >= 2 && argv[1][0] != L'-') {
        DWORD length = GetFullPathNameW(argv[1], ARRAYSIZE(path), path, NULL);
        if (!length || length >= ARRAYSIZE(path))
            return EXIT_FAILURE;
        module = LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        option_index = 2;
    } else {
        module = LoadLibraryW(L"d3d12.dll");
    }
    const WCHAR *mode = argc > option_index ? argv[option_index] : L"";
    const bool disabled = !wcscmp(mode, L"--disabled");
    const bool device_only = !wcscmp(mode, L"--device-only");
    const bool quick_present = !wcscmp(mode, L"--present");
    require(argc <= option_index + 1 && (!*mode || disabled || device_only || quick_present),
        "Usage: Kex8Vkd3dTest [KxDx.dll path] [--present | --device-only | --disabled]");
    if (!module) {
        fprintf(stderr, "Could not load D3D12, Win32 error %lu\n", (unsigned long)GetLastError());
        return EXIT_FAILURE;
    }
    PFN_D3D12_CREATE_DEVICE create_device = (PFN_D3D12_CREATE_DEVICE)GetProcAddress(module, "D3D12CreateDevice");
    if (!create_device)
        return EXIT_FAILURE;
    if (disabled) {
        ID3D12Device *device = NULL;
        HRESULT hr = create_device(NULL, D3D_FEATURE_LEVEL_11_0, IID_ID3D12Device, (void **)&device);
        require(hr == DXGI_ERROR_UNSUPPORTED && !device, "D3D12 was available with both backends disabled.");
        puts("D3D12 stub returned DXGI_ERROR_UNSUPPORTED.");
        return EXIT_SUCCESS;
    }

    typedef HRESULT (WINAPI *create_factory_fn)(REFIID, void **);
    create_factory_fn create_factory = (create_factory_fn)GetProcAddress(module, "CreateDXGIFactory1");
    PFN_D3D12_SERIALIZE_ROOT_SIGNATURE serialize = (PFN_D3D12_SERIALIZE_ROOT_SIGNATURE)
        GetProcAddress(module, "D3D12SerializeRootSignature");
    if (!create_factory || !serialize)
        return EXIT_FAILURE;

    ID3D12Device *device;
    CHECK(create_device(NULL, D3D_FEATURE_LEVEL_11_0, IID_ID3D12Device, (void **)&device));
    if (create_device(NULL, D3D_FEATURE_LEVEL_11_0, IID_ID3D12Device, NULL) != S_FALSE)
        return EXIT_FAILURE;
    IDXGIFactory1 *factory;
    CHECK(create_factory(IID_IDXGIFactory1, (void **)&factory));
    IDXGIAdapter1 *adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) == S_OK; ++i) {
        ID3D12Device *explicit_device = NULL;
        HRESULT hr = create_device((IUnknown *)adapter, D3D_FEATURE_LEVEL_11_0,
            IID_ID3D12Device, (void **)&explicit_device);
        printf("DXGI adapter %u returned %#lx\n", i, (unsigned long)hr);
        if (SUCCEEDED(hr)) {
            DXGI_ADAPTER_DESC desc;
            LUID luid;
            CHECK(adapter->GetDesc(&desc));
            luid = explicit_device->GetAdapterLuid();
            if (luid.LowPart != desc.AdapterLuid.LowPart || luid.HighPart != desc.AdapterLuid.HighPart)
                return EXIT_FAILURE;
            explicit_device->Release();
        }
        adapter->Release();
    }
    IDXGIFactory2 *factory2 = NULL;
    if (!device_only)
        CHECK(factory->QueryInterface(IID_IDXGIFactory2, (void **)&factory2));
    factory->Release();

    const D3D12_ROOT_SIGNATURE_DESC root_desc = {0};
    ID3DBlob *blob = NULL;
    CHECK(serialize(&root_desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, NULL));
    ID3D12RootSignature *root;
    CHECK(device->CreateRootSignature(0, blob->GetBufferPointer(),
        blob->GetBufferSize(), IID_ID3D12RootSignature, (void **)&root));
    root->Release();
    blob->Release();

    D3D12_COMMAND_QUEUE_DESC queue_desc = {D3D12_COMMAND_LIST_TYPE_DIRECT};
    ID3D12CommandQueue *queue;
    ID3D12CommandAllocator *allocator;
    ID3D12GraphicsCommandList *list;
    CHECK(device->CreateCommandQueue(&queue_desc, IID_ID3D12CommandQueue, (void **)&queue));
    CHECK(device->CreateCommandAllocator(queue_desc.Type, IID_ID3D12CommandAllocator, (void **)&allocator));
    CHECK(device->CreateCommandList(0, queue_desc.Type, allocator, NULL,
        IID_ID3D12GraphicsCommandList, (void **)&list));

    const unsigned int pattern = 0x10203040;
    D3D12_RESOURCE_DESC buffer_desc = {
        .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
        .Width = sizeof(pattern), .Height = 1, .DepthOrArraySize = 1, .MipLevels = 1,
        .SampleDesc = {1, 0}, .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
    };
    D3D12_HEAP_PROPERTIES heap = {.Type = D3D12_HEAP_TYPE_UPLOAD, .CreationNodeMask = 1, .VisibleNodeMask = 1};
    ID3D12Resource *upload, *readback;
    CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer_desc,
        D3D12_RESOURCE_STATE_GENERIC_READ, NULL, IID_ID3D12Resource, (void **)&upload));
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer_desc,
        D3D12_RESOURCE_STATE_COPY_DEST, NULL, IID_ID3D12Resource, (void **)&readback));
    void *mapped;
    CHECK(upload->Map(0, NULL, &mapped));
    memcpy(mapped, &pattern, sizeof(pattern));
    upload->Unmap(0, NULL);
    list->CopyBufferRegion(readback, 0, upload, 0, sizeof(pattern));
    CHECK(list->Close());

    ID3D12Fence *fence;
    CHECK(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_ID3D12Fence, (void **)&fence));
    HANDLE event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!event)
        return EXIT_FAILURE;
    ID3D12CommandList *commands[] = {(ID3D12CommandList *)list};
    queue->ExecuteCommandLists(1, commands);
    CHECK(queue->Signal(fence, 1));
    CHECK(fence->SetEventOnCompletion(1, event));
    if (WaitForSingleObject(event, 10000) != WAIT_OBJECT_0) {
        fprintf(stderr, "D3D12 command queue timed out\n");
        return EXIT_FAILURE;
    }
    CHECK(readback->Map(0, NULL, &mapped));
    int matches = memcmp(mapped, &pattern, sizeof(pattern)) == 0;
    readback->Unmap(0, NULL);

    CloseHandle(event);
    fence->Release();
    list->Release();
    allocator->Release();
    readback->Release();
    upload->Release();
    if (factory2) {
        const DWORD display_time = quick_present ? 0 : 500;
        present(factory2, device, queue, DXGI_FORMAT_B8G8R8A8_UNORM, display_time);
        present(factory2, device, queue, DXGI_FORMAT_R8G8B8A8_UNORM, display_time);
        factory2->Release();
    }
    queue->Release();
    device->Release();
    require(matches, "GPU readback did not match the uploaded data.");
    puts("D3D12 root signature, command submission, fence and GPU readback passed.");
    return EXIT_SUCCESS;
}
