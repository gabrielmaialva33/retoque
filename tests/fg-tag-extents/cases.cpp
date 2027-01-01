int main()
{
    Consumer output;
    State::Instance().currentFG = &output;
    Sl_Inputs input;
    ID3D12Resource texture;
    sl::Resource resource;
    resource.native = &texture;
    resource.state = 17;
    ID3D12GraphicsCommandList commands;
    const sl::BufferType types[] = { sl::kBufferTypeDepth, sl::kBufferTypeMotionVectors, sl::kBufferTypeHUDLessColor,
                                     sl::kBufferTypeUIColorAndAlpha };
    for (auto type : types)
    {
        sl::Extent extent { 64, 128, 1920, 1080 };
        sl::ResourceTag tag(&resource, type, sl::eValidUntilPresent, &extent);
        assert(input.reportResource(tag, &commands, 42));
        const auto& got = output.captured;
        assert(got.left == 128 && got.top == 64 && got.width == 1920 && got.height == 1080);
        assert(got.resource == &texture && got.cmdList == &commands && got.state == 17 && got.frameIndex == 2);
        assert(got.validity == FG_ResourceValidity::UntilPresent);
    }
    sl::ResourceTag whole(&resource, sl::kBufferTypeDepth, sl::eOnlyValidNow);
    assert(input.reportResource(whole, &commands, 0));
    assert(output.captured.left == 0 && output.captured.top == 0);
    assert(output.captured.width == 4096 && output.captured.height == 2160);
    assert(output.captured.validity == FG_ResourceValidity::ValidNow);
    whole.extent = sl::Extent { 100, 200, 0, 300 }; // An absent extent ignores its unused origin.
    assert(input.reportResource(whole, &commands, 0));
    assert(output.captured.left == 0 && output.captured.top == 0 && output.captured.width == 4096);

    sl::Extent edge { 2159, 4095, 1, 1 };
    sl::ResourceTag exact(&resource, sl::kBufferTypeMotionVectors, sl::eValidUntilPresent, &edge);
    assert(input.reportResource(exact, &commands, 42));
    assert(output.captured.left == 4095 && output.captured.top == 2159 && input.mvsWidth == 1);
    const sl::Extent invalid[] = {
        { 0, 4096, 1, 1 }, { 2160, 0, 1, 1 }, { 0, 4095, 2, 1 }, { 2159, 0, 1, 2 }, { 0, UINT32_MAX, UINT32_MAX, 1 }
    };
    for (const auto& extent : invalid)
    {
        const auto calls = output.calls;
        sl::ResourceTag tag(&resource, sl::kBufferTypeMotionVectors, sl::eValidUntilPresent, &extent);
        assert(!input.reportResource(tag, &commands, 42));
        assert(output.calls == calls && input.mvsWidth == 1 && input.mvsHeight == 1);
    }
    // The image's place in the backbuffer: a hudless the size of the backbuffer has it where the backbuffer does,
    // of any other size only the size is known, and a tagged backbuffer extent wins over both.
    sl::Extent letterbox { 270, 0, 3840, 1620 };
    sl::ResourceTag hudless(&resource, sl::kBufferTypeHUDLessColor, sl::eValidUntilPresent, &letterbox);
    texture.desc = { 3840, 2160 };
    assert(input.reportResource(hudless, &commands, 42));
    assert(output.rectWidth == 3840 && output.rectHeight == 1620 && output.posLeft == 0u && output.posTop == 270u);
    texture.desc = { 4096, 2160 };
    assert(input.reportResource(hudless, &commands, 42));
    assert(output.rectHeight == 1620 && !output.posLeft && !output.posTop);
    input._backbufferExtent = { 100, 200, 3000, 1500 };
    assert(input.reportResource(hudless, &commands, 42));
    assert(output.rectWidth == 3000 && output.rectHeight == 1500 && output.posLeft == 200u && output.posTop == 100u);
    input._backbufferExtent = { 1000, 0, 3840, 1620 }; // past the backbuffer, not used
    assert(input.reportResource(hudless, &commands, 42));
    assert(output.rectHeight == 1620 && !output.posLeft);
    input._backbufferExtent = {};
    // A UI tag only says it when there is no hudless.
    sl::Extent uiArea { 0, 0, 1000, 500 };
    sl::ResourceTag ui(&resource, sl::kBufferTypeUIColorAndAlpha, sl::eValidUntilPresent, &uiArea);
    output.hudless = true;
    assert(input.reportResource(ui, &commands, 42) && output.rectWidth == 3840);
    output.hudless = false;
    assert(input.reportResource(ui, &commands, 42) && output.rectWidth == 1000);

    // The distortion field comes with its conversion, and only for the outputs that use it.
    sl::ResourceTag field(&resource, sl::kBufferTypeBidirectionalDistortionField, sl::eValidUntilPresent);
    assert(input.reportResource(field, &commands, 42));
    assert(output.captured.type == FG_ResourceType::Distortion && output.captured.distortion);
    assert(output.captured.distortion->scale == 1.0f && output.captured.distortion->bias == 0.0f);
    sl::PrecisionInfo precision(sl::PrecisionInfo::eLinearTransform, -1.0f, 2.0f);
    field.next = &precision;
    assert(input.reportResource(field, &commands, 42));
    assert(output.captured.distortion->scale == 2.0f && output.captured.distortion->bias == -1.0f);
    const auto taken = output.calls;
    State::Instance().activeFgOutput = FGOutput::Reprojection;
    assert(!input.reportResource(field, &commands, 42) && output.calls == taken);
    State::Instance().activeFgOutput = FGOutput::FSRFG;
    assert(input.reportResource(whole, &commands, 42) && !output.captured.distortion);

    State::Instance().currentFG = nullptr;
    State::Instance().currentVkFG = &output;
    resource.native = reinterpret_cast<void*>(123);
    resource.width = 800;
    resource.height = 600;
    assert(input.reportResource(whole, &commands, 42));
    assert(output.vkCaptured.image == 123 && output.vkCaptured.width == 800 && output.vkCaptured.height == 600);
    assert(output.vkCaptured.left == 0 && output.vkCaptured.top == 0);
    sl::Extent vkArea { 20, 10, 700, 500 };
    sl::ResourceTag vkTag(&resource, sl::kBufferTypeDepth, sl::eValidUntilPresent, &vkArea);
    assert(input.reportResource(vkTag, &commands, 42));
    assert(output.vkCaptured.left == 10 && output.vkCaptured.top == 20 && output.vkCaptured.width == 700);
    std::cout << "Streamline D3D12 tag origins, fallback, bounds, image area, distortion and Vulkan passed\n";
}
