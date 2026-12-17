#ifndef COSMOE_MEDIA_FILE_PRIVATE_H
#define COSMOE_MEDIA_FILE_PRIVATE_H


#include <MediaDefs.h>
#include <MediaFormats.h>
#include <Message.h>

#include <vector>


class BDataIO;


namespace BPrivate { namespace media {

struct DecodedTrackInfo {
	media_format		format;
	media_format		encodedFormat;
	media_codec_info	codecInfo;
	BMessage		metaData;
	std::vector<uint8>	decodedData;
	int64				frameCount;
	bigtime_t			duration;
	// Decoded as it's read (MediaExtractor::ReadStream()): a source that
	// can't seek, such as a radio stream. Its length is unknown (0).
	bool				streaming;
};


class MediaExtractor {
public:
							MediaExtractor();
							~MediaExtractor();

	status_t				InitFromDataIO(BDataIO* source,
								const char* sourceName);
	status_t				InitCheck() const;
	int32					CountTracks() const;
	void				GetFileFormatInfo(media_file_format* fileFormat) const;
	status_t			GetMetaData(BMessage* data) const;
	status_t			GetStreamMetaData(int32 index, BMessage* data) const;
	const media_format*	EncodedFormat(int32 index) const;
	int64				CountFrames(int32 index) const;
	bigtime_t			Duration(int32 index) const;
	const DecodedTrackInfo*		TrackInfoAt(int32 index) const;
	const media_file_format&	FileFormat() const;
	const char*				Copyright() const;

	// The next frames of a streaming track, in its format; fewer (0) at
	// the end of the stream.
	int64					ReadStream(void* buffer, int64 frames);

	struct Stream;

private:
							MediaExtractor(const MediaExtractor&);
			MediaExtractor&	operator=(const MediaExtractor&);

	status_t				_InitStream(BDataIO* source,
								const char* sourceName);
	status_t				_DecodeMemory(const void* data, size_t size,
								const char* sourceName);
	void					_InitFileFormat(const char* sourceName);

private:
	status_t				fInitStatus;
	media_file_format		fFileFormat;
	BMessage			fMetaData;
	std::vector<DecodedTrackInfo>	fTracks;
	Stream*					fStream;
};


class MediaWriter {
};


class MediaStreamer {
};

} }


#endif