#include <sys/fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/videodev2.h>

#include <map>
#include <chrono>

#include "V4L2Encoder.h"
#include "Socket.h"
#include "Debug.h"


static constexpr int NUM_INPUT_BUFFERS = 6;
static constexpr int NUM_OUTPUT_BUFFERS = 12;

static int xioctl( int fd, unsigned long ctl, void* arg )
{
	int ret, num_tries = 10;

	do {
		ret = ioctl( fd, ctl, arg );
	} while (ret == -1 && errno == EINTR && num_tries-- > 0 );

	return ret;
}

static const std::map< V4L2Encoder::Format, std::string > formatToString = {
	{ V4L2Encoder::FORMAT_H264, "h264" },
	{ V4L2Encoder::FORMAT_MJPEG, "mjpeg" },
	{ V4L2Encoder::FORMAT_JPEG, "mjpeg" }
};


V4L2Encoder::V4L2Encoder()
	: VideoEncoder()
	, mVideoDevice( "/dev/video11" )
	, mFormat( FORMAT_H264 )
	, mBitrate( 4 * 1024 * 1024 )
	, mQuality( 100 )
	, mQualityMin( 0 )
	, mQualityMax( 100 )
	, mWidth( 0 )
	, mHeight( 0 )
	, mFramerate( 30 )
	, mIntraPeriod( 10 )
	, mMinQP( 0 )
	, mSliceMBs( 0 )
	, mOutputBufferSize( 512 << 10 )
	, mRateWindowStart( -1 )
	, mRateWindowBytes( 0 )
	, mInputMmap( false )
	, mInputStride( 0 )
	, mInputSize( 0 )
	, mReady( false )
	, mFD( -1 )
{
}


V4L2Encoder::~V4L2Encoder()
{
}


void V4L2Encoder::Setup()
{
	mReady = true;
	mFD = open( mVideoDevice.c_str(), O_RDWR | O_NONBLOCK, 0 );
	if ( mFD < 0 ) {
		throw std::runtime_error("failed to open V4L2 encoder");
	}
	gDebug() << "Opened V4L2Encoder on " << mVideoDevice << " as fd " << mFD;

	if ( mWidth == 0 or mHeight == 0 ) {
		mWidth = mInputWidth;
		mHeight = mInputHeight;
	}
	if ( mInputWidth == 0 or mInputHeight == 0 ) {
		mInputWidth = mWidth;
		mInputHeight = mHeight;
	}
	if ( mWidth == 0 or mHeight == 0 ) {
		throw std::runtime_error("V4L2Encoder : no resolution given");
	}
	if ( (uint32_t)mWidth != mInputWidth or (uint32_t)mHeight != mInputHeight ) {
		throw std::runtime_error("V4L2Encoder : cannot scale from " + std::to_string(mInputWidth) + "x" + std::to_string(mInputHeight) + " to " + std::to_string(mWidth) + "x" + std::to_string(mHeight));
	}

	gDebug() << "input resolution : " << mInputWidth << "x" << mInputHeight << ", " << mInputBytesPerLine << " bytes per line";

	v4l2_format fmt = {};
	fmt.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	fmt.fmt.pix_mp.width = mInputWidth;
	fmt.fmt.pix_mp.height = mInputHeight;
	// We assume YUV420 here, but it would be nice if we could do something
	// like info.pixel_format.toV4L2Fourcc();
	fmt.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_YUV420;
	fmt.fmt.pix_mp.plane_fmt[0].bytesperline = ( mInputBytesPerLine > 0 ? mInputBytesPerLine : mInputWidth );
	fmt.fmt.pix_mp.field = V4L2_FIELD_ANY;
// 	fmt.fmt.pix_mp.colorspace = get_v4l2_colorspace(info.colour_space); // TOD
	fmt.fmt.pix_mp.num_planes = 1;
	if ( xioctl( mFD, VIDIOC_S_FMT, &fmt ) < 0 ) {
		throw std::runtime_error("failed to set output format");
	}
	mInputStride = fmt.fmt.pix_mp.plane_fmt[0].bytesperline;
	mInputSize = fmt.fmt.pix_mp.plane_fmt[0].sizeimage;

	switch ( mFormat ) {
		case FORMAT_H264:
			SetupH264();
			break;
		case FORMAT_MJPEG:
			SetupMJPEG();
			break;
		case FORMAT_JPEG:
			SetupJPEG();
			break;
		default:
			throw std::runtime_error("unsupported format");
	}

	struct v4l2_streamparm parm = {};
	parm.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	parm.parm.output.timeperframe.numerator = 1000 / mFramerate;
	parm.parm.output.timeperframe.denominator = 1000;
	if ( xioctl( mFD, VIDIOC_S_PARM, &parm ) < 0 ) {
		throw std::runtime_error("failed to set streamparm");
	}

	// Request that the necessary buffers are allocated. The output queue
	// (input to the encoder) shares buffers from our caller as DMABUFs,
	// or uses our own m-mapped buffers when mInputMmap is set. Buffers for
	// the encoded bitstream must be allocated and m-mapped.

	v4l2_requestbuffers reqbufs = {};
	reqbufs.count = NUM_INPUT_BUFFERS;
	reqbufs.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	reqbufs.memory = mInputMmap ? V4L2_MEMORY_MMAP : V4L2_MEMORY_DMABUF;
	if ( xioctl( mFD, VIDIOC_REQBUFS, &reqbufs ) < 0 ) {
		throw std::runtime_error("request for input buffers failed");
	}
	gDebug() << "Got " << reqbufs.count << " input buffers";

	// We have to maintain a list of the buffers we can use when our caller gives
	// us another frame to encode.
	for (unsigned int i = 0; i < reqbufs.count; i++) {
		mInputBuffersAvailable.push(i);
		if ( mInputMmap ) {
			v4l2_plane planes[VIDEO_MAX_PLANES];
			v4l2_buffer buffer = {};
			buffer.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
			buffer.memory = V4L2_MEMORY_MMAP;
			buffer.index = i;
			buffer.length = 1;
			buffer.m.planes = planes;
			if ( xioctl( mFD, VIDIOC_QUERYBUF, &buffer ) < 0 ) {
				throw std::runtime_error("failed to query input buffer " + std::to_string(i));
			}
			BufferDescription inputBuf = {
				.mem = mmap( 0, buffer.m.planes[0].length, PROT_READ | PROT_WRITE, MAP_SHARED, mFD, buffer.m.planes[0].m.mem_offset ),
				.size = buffer.m.planes[0].length
			};
			if ( inputBuf.mem == MAP_FAILED ) {
				throw std::runtime_error("failed to mmap input buffer " + std::to_string(i));
			}
			mInputBuffers.push_back( inputBuf );
			v4l2_exportbuffer expbuf = {};
			expbuf.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
			expbuf.index = i;
			expbuf.plane = 0;
			expbuf.flags = O_RDWR | O_CLOEXEC;
			if ( xioctl( mFD, VIDIOC_EXPBUF, &expbuf ) < 0 ) {
				throw std::runtime_error("failed to export input buffer " + std::to_string(i));
			}
			mInputDmabufs.push_back( expbuf.fd );
		}
	}

	reqbufs = {};
	reqbufs.count = NUM_OUTPUT_BUFFERS;
	reqbufs.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	reqbufs.memory = V4L2_MEMORY_MMAP;
	if ( xioctl( mFD, VIDIOC_REQBUFS, &reqbufs ) < 0 ) {
		throw std::runtime_error("request for output buffers failed");
	}
	gDebug() << "Got " << reqbufs.count << " output buffers";
	mOutputBuffersCount = reqbufs.count;

	for ( uint32_t i = 0; i < reqbufs.count; i++ ) {
		v4l2_plane planes[VIDEO_MAX_PLANES];
		v4l2_buffer buffer = {};
		buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
		buffer.memory = V4L2_MEMORY_MMAP;
		buffer.index = i;
		buffer.length = 1;
		buffer.m.planes = planes;
		if ( xioctl( mFD, VIDIOC_QUERYBUF, &buffer ) < 0 ) {
			throw std::runtime_error("failed to output query buffer " + std::to_string(i));
		}
		BufferDescription outputBuf = {
			.mem = mmap( 0, buffer.m.planes[0].length, PROT_READ | PROT_WRITE, MAP_SHARED, mFD, buffer.m.planes[0].m.mem_offset ),
			.size = buffer.m.planes[0].length
		};
		if ( outputBuf.mem == MAP_FAILED ) {
			throw std::runtime_error("failed to mmap output buffer " + std::to_string(i));
		}
		mOutputBuffers.push_back( outputBuf );
		// Whilst we're going through all the output buffers, we may as well queue
		// them ready for the encoder to write into.
		if ( xioctl( mFD, VIDIOC_QBUF, &buffer ) < 0 ) {
			throw std::runtime_error("failed to queue output buffer " + std::to_string(i));
		}
	}

	// Enable streaming and we're done.

	v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	if ( xioctl( mFD, VIDIOC_STREAMON, &type ) < 0 ) {
		throw std::runtime_error("failed to start output streaming");
	}
	type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	if ( xioctl( mFD, VIDIOC_STREAMON, &type ) < 0 ) {
		throw std::runtime_error("failed to start output streaming");
	}
	gDebug() << "Codec streaming started";

	if ( mRecorder ) {
		mRecorderTrackId = mRecorder->AddVideoTrack( formatToString.at(mFormat), mWidth, mHeight, mFramerate, formatToString.at(mFormat) );
	}
	if ( mLink and not mLink->isConnected() ) {
		mLink->Connect();
		if ( mLink->isConnected() ) {
			gDebug() << "V4L2Encoder live output link connected !";
			mLink->setBlocking( false );
		}
	}

	Thread::setName( "V4L2Encoder::pollThread" );
	Thread::Start();
}


void V4L2Encoder::SetupH264()
{
	v4l2_control ctrl = {};
	{
		ctrl.id = V4L2_CID_MPEG_VIDEO_BITRATE;
		ctrl.value = mBitrate;
		if ( xioctl( mFD, VIDIOC_S_CTRL, &ctrl ) < 0 ) {
			throw std::runtime_error("failed to set bitrate peak");
		}
	}

	{
		ctrl.id = V4L2_CID_MPEG_VIDEO_BITRATE_MODE;
		ctrl.value = V4L2_MPEG_VIDEO_BITRATE_MODE_VBR;
		if ( xioctl( mFD, VIDIOC_S_CTRL, &ctrl ) < 0 ) {
			throw std::runtime_error("failed to set bitrate mode");
		}
	}

	{
		ctrl.id = V4L2_CID_MPEG_VIDEO_H264_PROFILE;
		ctrl.value = V4L2_MPEG_VIDEO_H264_PROFILE_HIGH;
		if ( xioctl( mFD, VIDIOC_S_CTRL, &ctrl ) < 0 ) {
			throw std::runtime_error("failed to set profile");
		}
	}

	{
		ctrl.id = V4L2_CID_MPEG_VIDEO_H264_LEVEL;
		ctrl.value = V4L2_MPEG_VIDEO_H264_LEVEL_4_2;
		if ( xioctl( mFD, VIDIOC_S_CTRL, &ctrl ) < 0 ) {
			throw std::runtime_error("failed to set level");
		}
	}

	{
		ctrl.id = V4L2_CID_MPEG_VIDEO_H264_I_PERIOD;
		ctrl.value = mIntraPeriod;
		if ( xioctl( mFD, VIDIOC_S_CTRL, &ctrl ) < 0 ) {
			throw std::runtime_error("failed to set intra period");
		}
	}

	if ( mMinQP > 0 ) {
		ctrl.id = V4L2_CID_MPEG_VIDEO_H264_MIN_QP;
		ctrl.value = mMinQP;
		if ( xioctl( mFD, VIDIOC_S_CTRL, &ctrl ) < 0 ) {
			throw std::runtime_error("failed to set minimum QP");
		}
	}

	if ( mSliceMBs > 0 ) {
		// Needs the patched bcm2835-codec module (tools/bcm2835-codec-slices)
		ctrl.id = V4L2_CID_MPEG_VIDEO_MULTI_SLICE_MAX_MB;
		ctrl.value = mSliceMBs;
		if ( xioctl( mFD, VIDIOC_S_CTRL, &ctrl ) < 0 ) {
			throw std::runtime_error("failed to set slice size, is the patched bcm2835-codec module loaded ?");
		}
	}

	{
		ctrl.id = V4L2_CID_MPEG_VIDEO_REPEAT_SEQ_HEADER;
		ctrl.value = 1; // Inline headers
		if ( xioctl( mFD, VIDIOC_S_CTRL, &ctrl ) < 0 ) {
			throw std::runtime_error("failed to set inline headers");
		}
	}

	v4l2_format fmt = {};
	fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	fmt.fmt.pix_mp.width = mWidth;
	fmt.fmt.pix_mp.height = mHeight;
	fmt.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_H264;
	fmt.fmt.pix_mp.field = V4L2_FIELD_ANY;
	fmt.fmt.pix_mp.colorspace = V4L2_COLORSPACE_DEFAULT;
	fmt.fmt.pix_mp.num_planes = 1;
	fmt.fmt.pix_mp.plane_fmt[0].bytesperline = 0;
	fmt.fmt.pix_mp.plane_fmt[0].sizeimage = mOutputBufferSize;
	if ( xioctl( mFD, VIDIOC_S_FMT, &fmt ) < 0 ) {
		throw std::runtime_error("failed to set output format");
	}
	gDebug() << "Encoded buffers of " << fmt.fmt.pix_mp.plane_fmt[0].sizeimage << " bytes";
}


// Video encoder (/dev/video11), the bcm2835-codec module must be patched to allow more than 1920 wide and 25 Mbit/s
void V4L2Encoder::SetupMJPEG()
{
	{
		v4l2_control ctrl = {};
		ctrl.id = V4L2_CID_MPEG_VIDEO_BITRATE_MODE;
		ctrl.value = V4L2_MPEG_VIDEO_BITRATE_MODE_VBR;
		if ( xioctl( mFD, VIDIOC_S_CTRL, &ctrl ) < 0 ) {
			throw std::runtime_error("failed to set bitrate mode");
		}
	}
	{
		v4l2_control ctrl = {};
		ctrl.id = V4L2_CID_MPEG_VIDEO_BITRATE;
		ctrl.value = mBitrate;
		if ( xioctl( mFD, VIDIOC_S_CTRL, &ctrl ) < 0 ) {
			throw std::runtime_error("failed to set bitrate " + std::to_string(mBitrate) + ", is the patched bcm2835-codec module loaded ?");
		}
	}

	v4l2_format fmt = {};
	fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	fmt.fmt.pix_mp.width = mWidth;
	fmt.fmt.pix_mp.height = mHeight;
	fmt.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_MJPEG;
	fmt.fmt.pix_mp.field = V4L2_FIELD_ANY;
	fmt.fmt.pix_mp.colorspace = V4L2_COLORSPACE_DEFAULT;
	fmt.fmt.pix_mp.num_planes = 1;
	fmt.fmt.pix_mp.plane_fmt[0].bytesperline = 0;
	fmt.fmt.pix_mp.plane_fmt[0].sizeimage = mWidth * mHeight;
	if ( xioctl( mFD, VIDIOC_S_FMT, &fmt ) < 0 ) {
		throw std::runtime_error("failed to set output format");
	}
	if ( fmt.fmt.pix_mp.width != (uint32_t)mWidth or fmt.fmt.pix_mp.height != (uint32_t)mHeight ) {
		throw std::runtime_error("MJPEG encoder clamped the size to " + std::to_string(fmt.fmt.pix_mp.width) + "x" + std::to_string(fmt.fmt.pix_mp.height) + ", is the patched bcm2835-codec module loaded ?");
	}
	gDebug() << "MJPEG bitrate " << mBitrate << ", encoded buffers of " << fmt.fmt.pix_mp.plane_fmt[0].sizeimage << " bytes";
}

// Image encoder (/dev/video31), needs a bcm2835-codec module allowing more than 1920 wide
// With quality_min set, the quality is adjusted to keep the bitrate under its target
void V4L2Encoder::SetupJPEG()
{
	if ( mQualityMin > 0 ) {
		mQuality = std::max( mQualityMin, std::min( mQualityMax, mQuality ) );
	}
	v4l2_control ctrl = {};
	ctrl.id = V4L2_CID_JPEG_COMPRESSION_QUALITY;
	ctrl.value = mQuality;
	if ( xioctl( mFD, VIDIOC_S_CTRL, &ctrl ) < 0 ) {
		throw std::runtime_error("failed to set JPEG quality, is video_device the image encoder (/dev/video31) ?");
	}

	v4l2_format fmt = {};
	fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	fmt.fmt.pix_mp.width = mWidth;
	fmt.fmt.pix_mp.height = mHeight;
	fmt.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_JPEG;
	fmt.fmt.pix_mp.field = V4L2_FIELD_ANY;
	fmt.fmt.pix_mp.colorspace = V4L2_COLORSPACE_DEFAULT;
	fmt.fmt.pix_mp.num_planes = 1;
	fmt.fmt.pix_mp.plane_fmt[0].bytesperline = 0;
	fmt.fmt.pix_mp.plane_fmt[0].sizeimage = mWidth * mHeight;
	if ( xioctl( mFD, VIDIOC_S_FMT, &fmt ) < 0 ) {
		throw std::runtime_error("failed to set output format");
	}
	if ( fmt.fmt.pix_mp.width != (uint32_t)mWidth or fmt.fmt.pix_mp.height != (uint32_t)mHeight ) {
		throw std::runtime_error("JPEG encoder clamped the size to " + std::to_string(fmt.fmt.pix_mp.width) + "x" + std::to_string(fmt.fmt.pix_mp.height) + ", is the patched bcm2835-codec module loaded ?");
	}
	gDebug() << "JPEG quality " << mQuality << ", encoded buffers of " << fmt.fmt.pix_mp.plane_fmt[0].sizeimage << " bytes";
	if ( mQualityMin > 0 ) {
		gDebug() << "JPEG quality regulated between " << mQualityMin << " and " << mQualityMax << " for " << mBitrate << " bit/s";
	}
}


// One quality step per second at most: the encoder shifts the mean brightness with the quality
void V4L2Encoder::RegulateQuality( int64_t timestamp_us, size_t size )
{
	int64_t elapsed = timestamp_us - mRateWindowStart;
	if ( mRateWindowStart < 0 or elapsed < 0 or elapsed > 2000000 ) {
		mRateWindowStart = timestamp_us;
		mRateWindowBytes = 0;
		return;
	}
	mRateWindowBytes += size;
	if ( elapsed < 1000000 ) {
		return;
	}

	int64_t rate = mRateWindowBytes * 8 * 1000000 / elapsed;
	mRateWindowStart = timestamp_us;
	mRateWindowBytes = 0;

	int32_t quality = mQuality;
	if ( rate > mBitrate ) {
		quality--;
	} else if ( rate < (int64_t)mBitrate * 85 / 100 ) {
		quality++;
	}
	quality = std::max( mQualityMin, std::min( mQualityMax, quality ) );
	if ( quality == mQuality ) {
		return;
	}

	v4l2_control ctrl = {};
	ctrl.id = V4L2_CID_JPEG_COMPRESSION_QUALITY;
	ctrl.value = quality;
	if ( xioctl( mFD, VIDIOC_S_CTRL, &ctrl ) < 0 ) {
		gWarning() << "Failed to set JPEG quality " << quality << " : " << strerror(errno);
		return;
	}
	mQuality = quality;
}


int64_t tt = 0;

void V4L2Encoder::EnqueueBuffer( size_t size, void* mem, int64_t timestamp_us, int fd )
{
	// fDebug( size, mem, timestamp_us, fd );
	// gDebug() << "Enqueuing at " << ( 1000000 / ( timestamp_us - tt ) ) << "FPS";
	// tt = timestamp_us;

	if ( not mReady ) {
		Setup();
		usleep( 10 * 1000 );
	}

	if ( ( not mRecorder or not mRecorder->recording() ) and ( not mLink or not mLink->isConnected() ) ) {
		return;
	}

	// We need to find an available output buffer (input to the codec) to
	// "wrap" the DMABUF.
	int index = AcquireInput();
	if ( index < 0 ) {
		// gWarning() << "No buffers available to queue codec input, dropping frame";
		return;
	}
	QueueInput( index, size, timestamp_us, fd );
}


int V4L2Encoder::AcquireInput()
{
	std::lock_guard<std::mutex> lock(mInputBuffersAvailableMutex);
	if ( mInputBuffersAvailable.empty() ) {
		return -1;
	}
	int index = mInputBuffersAvailable.front();
	mInputBuffersAvailable.pop();
	return index;
}


void V4L2Encoder::ReleaseInput( int index )
{
	std::lock_guard<std::mutex> lock(mInputBuffersAvailableMutex);
	mInputBuffersAvailable.push( index );
}


size_t V4L2Encoder::FreeInputs()
{
	std::lock_guard<std::mutex> lock(mInputBuffersAvailableMutex);
	return mInputBuffersAvailable.size();
}


void V4L2Encoder::QueueInput( int index, size_t size, int64_t timestamp_us, int fd )
{
	v4l2_buffer buf = {};
	v4l2_plane planes[VIDEO_MAX_PLANES] = {};
	buf.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	buf.index = index;
	buf.field = V4L2_FIELD_NONE;
	buf.memory = mInputMmap ? V4L2_MEMORY_MMAP : V4L2_MEMORY_DMABUF;
	buf.length = 1;
	buf.timestamp.tv_sec = timestamp_us / 1000000;
	buf.timestamp.tv_usec = timestamp_us % 1000000;
	buf.m.planes = planes;
	if ( not mInputMmap ) {
		buf.m.planes[0].m.fd = fd;
		buf.m.planes[0].length = size;
	}
	buf.m.planes[0].bytesused = size;

	if ( xioctl( mFD, VIDIOC_QBUF, &buf ) < 0 ) {
		throw std::runtime_error("failed to queue input to codec : " + std::string(strerror(errno)));
	}
}


bool V4L2Encoder::run()
{
	// Inputs and encoded frames are dequeued independently : the encoder does not
	// always give back exactly one encoded buffer per input
	pollfd p = { mFD, POLLIN | POLLOUT, 0 };
	int ret = poll( &p, 1, 10 );
	if ( ret < 0 ) {
		if ( errno == EINTR ) {
			return true;
		}
		throw std::runtime_error("unexpected errno " + std::to_string(errno) + " from poll");
	}
	if ( ret == 0 ) {
		return true;
	}

	while ( true ) {
		v4l2_plane planes[VIDEO_MAX_PLANES] = {};
		v4l2_buffer buf = {};
		buf.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
		buf.memory = mInputMmap ? V4L2_MEMORY_MMAP : V4L2_MEMORY_DMABUF;
		buf.length = 1;
		buf.m.planes = planes;
		if ( xioctl( mFD, VIDIOC_DQBUF, &buf ) < 0 ) {
			break;
		}
		ReleaseInput( buf.index );
	}

	while ( true ) {
		v4l2_plane planes[VIDEO_MAX_PLANES] = {};
		v4l2_buffer buf = {};
		buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
		buf.memory = V4L2_MEMORY_MMAP;
		buf.length = 1;
		buf.m.planes = planes;
		if ( xioctl( mFD, VIDIOC_DQBUF, &buf ) < 0 ) {
			break;
		}
		if ( buf.m.planes[0].bytesused >= buf.m.planes[0].length ) {
			gWarning() << "Encoded frame fills the whole output buffer (" << buf.m.planes[0].length << " bytes), it is probably split";
		}
		int64_t timestamp_us = (buf.timestamp.tv_sec * (int64_t)1000000) + buf.timestamp.tv_usec;
		if ( mFormat == FORMAT_JPEG and mQualityMin > 0 ) {
			RegulateQuality( timestamp_us, buf.m.planes[0].bytesused );
		}
		bool keyframe = ( mFormat == FORMAT_JPEG ) or ( mFormat == FORMAT_MJPEG ) or ( buf.flags & V4L2_BUF_FLAG_KEYFRAME );
		OutputFrame( timestamp_us, (const uint8_t*)mOutputBuffers[buf.index].mem, buf.m.planes[0].bytesused, keyframe );

		v4l2_buffer buf2 = {};
		v4l2_plane planes2[VIDEO_MAX_PLANES] = {};
		buf2.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
		buf2.memory = V4L2_MEMORY_MMAP;
		buf2.index = buf.index;
		buf2.length = 1;
		buf2.m.planes = planes2;
		buf2.m.planes[0].bytesused = 0;
		buf2.m.planes[0].length = buf.m.planes[0].length;
		if ( xioctl( mFD, VIDIOC_QBUF, &buf2 ) < 0 ) {
			throw std::runtime_error("failed to re-queue encoded buffer");
		}
	}

	return true;
}


void V4L2Encoder::OutputFrame( int64_t timestamp_us, const uint8_t* data, size_t size, bool keyframe )
{
	if ( mRecorder and (int32_t)mRecorderTrackId != -1 ) {
		mRecorder->WriteSample( mRecorderTrackId, timestamp_us, (void*)data, size, keyframe );
	}
	if ( mLink and mLink->isConnected() ) {
		if ( dynamic_cast<Socket*>(mLink) ) {
			uint32_t dummy = 0;
			mLink->Read( &dummy, sizeof(dummy), 0 ); // Dummy Read to get sockaddr_t from client
		}
		int err = mLink->Write( (uint8_t*)data, size, false, 0 );
		if ( err < 0 ) {
			gWarning() << "Link->Write() error : " << strerror(errno) << " (" << errno << ")";
		}
	}
}
