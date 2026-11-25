// An XP3 member read through krkrvita::ReadAhead. Decoders and plugins often
// read a member a few bytes at a time, and every XP3 read runs the extraction
// filter: for a game whose decryption is an xp3filter.tjs script, one script
// call per read (RIDDLE JOKER: a stand image read as 4,900 reads took 7.5 s).
class tTVPXP3ReadAheadStream : public tTJSBinaryStream {
public:
    explicit tTVPXP3ReadAheadStream(tTJSBinaryStream* stream)
        : stream_(stream), ahead_(*stream, stream->GetSize()) {}

    tjs_uint64 TJS_INTF_METHOD Seek(tjs_int64 offset, tjs_int whence) override {
        tjs_int64 base;
        switch (whence) {
        case TJS_BS_SEEK_SET: base = 0; break;
        case TJS_BS_SEEK_CUR: base = static_cast<tjs_int64>(ahead_.position()); break;
        case TJS_BS_SEEK_END: base = static_cast<tjs_int64>(ahead_.size()); break;
        default: return ahead_.position();
        }
        const tjs_int64 target = base + offset;
        if (target >= 0 && target <= static_cast<tjs_int64>(ahead_.size()))
            ahead_.seek(static_cast<tjs_uint64>(target));
        return ahead_.position();
    }
    tjs_uint TJS_INTF_METHOD Read(void* buffer, tjs_uint size) override {
        return ahead_.read(buffer, size);
    }
    tjs_uint TJS_INTF_METHOD Write(const void*, tjs_uint) override { return 0; }
    tjs_uint64 TJS_INTF_METHOD GetSize() override { return ahead_.size(); }

private:
    std::unique_ptr<tTJSBinaryStream> stream_;
    krkrvita::ReadAhead<tTJSBinaryStream> ahead_;
};
