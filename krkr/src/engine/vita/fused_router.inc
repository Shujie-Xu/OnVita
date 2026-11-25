bool TVPIsBuiltinGraphicRouter(const tTVPGraphicHandlerType* handler) {
    return !handler->IsPlugin && handler->LoadHandler == TVPLoadGraphicRouter;
}
