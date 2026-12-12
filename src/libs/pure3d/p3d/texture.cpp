/*===========================================================================
    texture.cpp

    Copyright (c)2000 Radical Entertainment, Inc.
    All rights reserved.
===========================================================================*/
#include <p3d/texture.hpp>
#include <p3d/image.hpp>
#include <p3d/imagefactory.hpp>
#include <p3d/imageconverter.hpp>
#include <p3d/utility.hpp>
#include <p3d/file.hpp>
#include <p3d/chunkfile.hpp>
#include <constants/chunks.h>
#include <constants/chunkids.hpp>
#include <constants/srrchunks.h> // For SetChunk.
#ifdef RAD_WIN32
#include <pddi/gl/gltex.hpp>
#include <SDL2/SDL.h>
#include <libpng16/png.h>
#include <cstring>
#include <cstdlib>
#include <direct.h>
#include <sys/stat.h>
#include <io.h>

#ifndef MAX_PATH
#define MAX_PATH 260
#endif

namespace
{
bool IsWorldTextureArchive(const char* filename)
{
    if (!filename)
        return false;
    const char* basename = filename;
    for (const char* ch = filename; *ch; ++ch)
    {
        if (*ch == '/' || *ch == '\\')
            basename = ch + 1;
    }
    const auto length = std::strlen(basename);
    if (length < 7 || _stricmp(basename + length - 4, ".p3d") != 0)
        return false;

    const char first = static_cast<char>(basename[0] | 0x20);
    if (first == 'b' && basename[1] == '0' && basename[2] >= '0' && basename[2] <= '7')
    {
        const char* suffix = basename + 3;
        return _stricmp(suffix, ".p3d") == 0 || _stricmp(suffix, "l.p3d") == 0 ||
            _stricmp(suffix, "m.p3d") == 0 || _stricmp(suffix, "s.p3d") == 0 ||
            _stricmp(suffix, "st.p3d") == 0;
    }
    if (first != 'l' || basename[1] < '1' || basename[1] > '7')
        return false;

    const char* section = basename + 2;
    if (_stricmp(section, "_terra.p3d") == 0)
        return true;
    if (_strnicmp(section, "_sr", 3) == 0)
        return section[3] >= '1' && section[3] <= '3' && _stricmp(section + 4, "p.p3d") == 0;
    const char type = static_cast<char>(section[0] | 0x20);
    return (type == 'z' || type == 'r' || type == 'i') &&
        section[1] >= '0' && section[1] <= '9';
}

//-----------------------------------------------------------------------------
// Texture packs
//-----------------------------------------------------------------------------
// A texture pack is a folder of PNG images, by default "texturepack" next to
// the game (SRR2_TEXTURE_PACK names another). As each texture loads, the game
// looks for
//
//     <pack>\<archive>\<texture>.png    e.g. texturepack\homer\homer_m.png
//     <pack>\<texture>.png              e.g. texturepack\homer_m.png
//
// where <archive> is the .p3d file the texture comes from and <texture> is
// its name with any image extension removed. The first match is drawn in
// place of the original at whatever size it has, so packs can hold higher
// resolution copies; sizes need not be powers of two.
//
// SRR2_TEXTURE_DUMP=1 writes every texture as it loads to
// texturedump\<archive>\<texture>.png, the same layout, to start a pack from.
//
// Buffers here come from malloc rather than new: the game routes new to
// fixed-size heaps that are not sized for high resolution images.
const char* TexturePackRoot()
{
    static const char* const root = [] () -> const char* {
        const char* setting = SDL_getenv("SRR2_TEXTURE_PACK");
        const char* folder = (setting && *setting) ? setting : "texturepack";
        struct _stat64 info;
        if (_stat64(folder, &info) != 0 || !(info.st_mode & _S_IFDIR))
            return nullptr;
        SDL_Log("Texture pack: using %s", folder);
        return folder;
    }();
    return root;
}

bool TextureDumpEnabled()
{
    static const bool enabled = [] {
        const char* setting = SDL_getenv("SRR2_TEXTURE_DUMP");
        return setting && std::strcmp(setting, "1") == 0;
    }();
    return enabled;
}

bool FileExists(const char* path)
{
    struct _stat64 info;
    return _stat64(path, &info) == 0 && (info.st_mode & _S_IFREG);
}

// Copies the file name part of an archive path without its extension.
void ArchiveStem(const char* filename, char* out, size_t size)
{
    const char* basename = filename ? filename : "";
    for (const char* ch = basename; *ch; ++ch)
    {
        if (*ch == '/' || *ch == '\\' || *ch == ':')
            basename = ch + 1;
    }
    SDL_strlcpy(out, basename, size);
    if (char* dot = std::strrchr(out, '.'))
        *dot = '\0';
    if (!*out)
        SDL_strlcpy(out, "unknown", size);
}

// Turns a texture name into a file name: drops an image extension and
// replaces characters Windows does not allow in file names.
void TextureFileStem(const char* name, char* out, size_t size)
{
    SDL_strlcpy(out, name, size);
    if (char* dot = std::strrchr(out, '.'))
    {
        static const char* const extensions[] = { ".bmp", ".tga", ".png", ".dds", ".jpg", ".tif", ".psd" };
        for (const char* extension : extensions)
        {
            if (_stricmp(dot, extension) == 0)
            {
                *dot = '\0';
                break;
            }
        }
    }
    for (char* ch = out; *ch; ++ch)
    {
        if (std::strchr("<>:\"/\\|?*", *ch) || static_cast<unsigned char>(*ch) < 32)
            *ch = '_';
    }
    if (!*out)
        SDL_strlcpy(out, "unnamed", size);
}

// Loads a PNG as 8-bit RGBA, bottom row first. Returns a malloc'd buffer.
unsigned char* ReadPng(const char* path, int& width, int& height)
{
    png_image image = {};
    image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&image, path))
    {
        SDL_Log("Texture pack: could not read %s: %s", path, image.message);
        return nullptr;
    }
    image.format = PNG_FORMAT_RGBA;
    const size_t stride = PNG_IMAGE_ROW_STRIDE(image);
    unsigned char* pixels = static_cast<unsigned char*>(malloc(PNG_IMAGE_BUFFER_SIZE(image, stride)));
    // A negative stride stores the rows bottom-up, as OpenGL expects them.
    if (!pixels || !png_image_finish_read(&image, nullptr, pixels, -static_cast<png_int_32>(stride), nullptr))
    {
        SDL_Log("Texture pack: could not decode %s: %s", path, image.message);
        png_image_free(&image);
        free(pixels);
        return nullptr;
    }
    width = static_cast<int>(image.width);
    height = static_cast<int>(image.height);
    return pixels;
}

void DumpTexture(pglTexture& texture, const char* archive, const char* stem)
{
    char path[MAX_PATH];
    SDL_snprintf(path, sizeof(path), "texturedump\\%s\\%s.png", archive, stem);
    if (FileExists(path))
        return;

    const int width = texture.GetWidth();
    const int height = texture.GetHeight();
    unsigned char* pixels = static_cast<unsigned char*>(malloc(static_cast<size_t>(width) * height * 4));
    if (!pixels || !texture.ReadImage(pixels))
    {
        free(pixels);
        return;
    }

    char folder[MAX_PATH];
    _mkdir("texturedump");
    SDL_snprintf(folder, sizeof(folder), "texturedump\\%s", archive);
    _mkdir(folder);

    png_image image = {};
    image.version = PNG_IMAGE_VERSION;
    image.width = static_cast<png_uint_32>(width);
    image.height = static_cast<png_uint_32>(height);
    image.format = PNG_FORMAT_RGBA;
    if (!png_image_write_to_file(&image, path, 0, pixels, -width * 4, nullptr))
        SDL_Log("Texture dump: could not write %s: %s", path, image.message);
    free(pixels);
}

//-----------------------------------------------------------------------------
// Decoding ahead
//-----------------------------------------------------------------------------
// The textures of an archive load one after another, and decoding their pack
// images one at a time roughly doubles a level's load time. When the first
// texture of an archive asks for its pack image, every image in that
// archive's pack folder starts decoding on worker threads; each request then
// takes its image from there, waiting for it or decoding it itself if no
// worker has started on it yet.
//
// Workers use only malloc and SDL threads: the game's operator new uses
// fixed-size heaps that are not meant for other threads.
const int kJobPending = 0;
const int kJobWorking = 1;
const int kJobDone = 2;
const int kMaxDecodedKilobytes = 384 * 1024;
const int kMaxWorkers = 6;
const int kMinJobsForWorkers = 8;

struct DecodeJob
{
    char path[MAX_PATH];
    unsigned char* pixels;
    int width, height;
    SDL_atomic_t state;
};

struct DecodeBatch
{
    char archive[128];
    DecodeJob* jobs;
    int count;
    SDL_atomic_t next;
    SDL_atomic_t decodedKilobytes;   // decoded but not yet taken
    SDL_Thread* workers[kMaxWorkers];
    int workerCount;
};

DecodeBatch s_batch = {};

int Kilobytes(int width, int height)
{
    return static_cast<int>((static_cast<long long>(width) * height * 4 + 1023) / 1024);
}

void Decode(DecodeJob& job)
{
    job.pixels = ReadPng(job.path, job.width, job.height);
    if (job.pixels)
        SDL_AtomicAdd(&s_batch.decodedKilobytes, Kilobytes(job.width, job.height));
    SDL_AtomicSet(&job.state, kJobDone);
}

int SDLCALL DecodeWorker(void*)
{
    for (;;)
    {
        // Stay within the memory budget; the loading thread decodes for
        // itself whatever it needs in the meantime.
        while (SDL_AtomicGet(&s_batch.decodedKilobytes) > kMaxDecodedKilobytes &&
               SDL_AtomicGet(&s_batch.next) < s_batch.count)
            SDL_Delay(1);
        const int index = SDL_AtomicAdd(&s_batch.next, 1);
        if (index >= s_batch.count)
            return 0;
        DecodeJob& job = s_batch.jobs[index];
        if (SDL_AtomicCAS(&job.state, kJobPending, kJobWorking))
            Decode(job);
    }
}

void FinishBatch()
{
    SDL_AtomicSet(&s_batch.next, s_batch.count);
    for (int i = 0; i < s_batch.workerCount; ++i)
        SDL_WaitThread(s_batch.workers[i], nullptr);
    for (int i = 0; i < s_batch.count; ++i)
        free(s_batch.jobs[i].pixels);
    free(s_batch.jobs);
    s_batch = DecodeBatch {};
}

void StartBatch(const char* root, const char* archive)
{
    FinishBatch();
    SDL_strlcpy(s_batch.archive, archive, sizeof(s_batch.archive));

    char pattern[MAX_PATH];
    SDL_snprintf(pattern, sizeof(pattern), "%s\\%s\\*.png", root, archive);
    int capacity = 0;
    _finddata64i32_t found;
    intptr_t search = _findfirst64i32(pattern, &found);
    if (search == -1)
        return;
    do
    {
        if (found.attrib & _A_SUBDIR)
            continue;
        if (s_batch.count == capacity)
        {
            capacity = capacity ? capacity * 2 : 64;
            auto* grown = static_cast<DecodeJob*>(realloc(s_batch.jobs, sizeof(DecodeJob) * capacity));
            if (!grown)
                break;
            s_batch.jobs = grown;
        }
        DecodeJob& job = s_batch.jobs[s_batch.count++];
        SDL_snprintf(job.path, sizeof(job.path), "%s\\%s\\%s", root, archive, found.name);
        job.pixels = nullptr;
        job.width = job.height = 0;
        SDL_AtomicSet(&job.state, kJobPending);
    } while (_findnext64i32(search, &found) == 0);
    _findclose(search);

    if (s_batch.count < kMinJobsForWorkers)
        return;
    int workers = SDL_GetCPUCount() - 1;
    workers = workers < 1 ? 1 : (workers > kMaxWorkers ? kMaxWorkers : workers);
    for (int i = 0; i < workers; ++i)
    {
        SDL_Thread* thread = SDL_CreateThread(DecodeWorker, "texture pack", nullptr);
        if (!thread)
            break;
        s_batch.workers[s_batch.workerCount++] = thread;
    }
}

// Reads a pack image, from the decoded batch when it is part of it.
unsigned char* ReadPackImage(const char* root, const char* archive, const char* path, int& width, int& height)
{
    if (_stricmp(s_batch.archive, archive) != 0)
        StartBatch(root, archive);

    for (int i = 0; i < s_batch.count; ++i)
    {
        DecodeJob& job = s_batch.jobs[i];
        if (_stricmp(job.path, path) != 0)
            continue;
        if (SDL_AtomicCAS(&job.state, kJobPending, kJobWorking))
            Decode(job);
        while (SDL_AtomicGet(&job.state) != kJobDone)
            SDL_Delay(0);
        unsigned char* pixels = job.pixels;
        job.pixels = nullptr;
        if (pixels)
            SDL_AtomicAdd(&s_batch.decodedKilobytes, -Kilobytes(job.width, job.height));
        width = job.width;
        height = job.height;
        return pixels;
    }
    return ReadPng(path, width, height);
}

// Finds the pack image for a texture: in its archive's folder first, then at
// the top of the pack.
bool FindPackImage(const char* root, const char* archive, const char* stem, char* path, size_t size)
{
    SDL_snprintf(path, size, "%s\\%s\\%s.png", root, archive, stem);
    if (FileExists(path))
        return true;
    SDL_snprintf(path, size, "%s\\%s.png", root, stem);
    return FileExists(path);
}

void ApplyTexturePack(pglTexture& texture, const char* name, const char* archivePath)
{
    const char* root = TexturePackRoot();
    const bool dump = TextureDumpEnabled();
    if (!root && !dump)
        return;

    char archive[128], stem[128];
    ArchiveStem(archivePath, archive, sizeof(archive));
    TextureFileStem(name, stem, sizeof(stem));

    if (dump)
        DumpTexture(texture, archive, stem);
    if (!root)
        return;

    char path[MAX_PATH];
    if (!FindPackImage(root, archive, stem, path, sizeof(path)))
        return;

    int width = 0, height = 0;
    unsigned char* pixels = ReadPackImage(root, archive, path, width, height);
    if (!pixels)
        return;

    const int originalWidth = texture.GetWidth();
    const int originalHeight = texture.GetHeight();
    if (width * originalHeight != height * originalWidth)
        SDL_Log("Texture pack: %s is %dx%d but the original is %dx%d; it will be stretched",
                path, width, height, originalWidth, originalHeight);

    if (texture.SetReplacement(width, height, pixels))
        SDL_Log("Texture pack: %s (%dx%d, was %dx%d)", path, width, height, originalWidth, originalHeight);
    else
        SDL_Log("Texture pack: %s is too large for this graphics card (%dx%d)", path, width, height);
}
}

unsigned char* LoadTexturePackImage(const char* name, const char* archivePath, int& width, int& height)
{
    const char* root = TexturePackRoot();
    if (!root)
        return nullptr;

    char archive[128], stem[128], path[MAX_PATH];
    ArchiveStem(archivePath, archive, sizeof(archive));
    TextureFileStem(name, stem, sizeof(stem));
    if (!FindPackImage(root, archive, stem, path, sizeof(path)))
        return nullptr;

    unsigned char* pixels = ReadPackImage(root, archive, path, width, height);
    if (pixels)
        SDL_Log("Texture pack: %s (%dx%d)", path, width, height);
    return pixels;
}
#endif

tTexture::tTexture() : texture(NULL)
{
}

tTexture::~tTexture()
{
    tRefCounted::Release(texture);
}

void tTexture::SetTexture(pddiTexture* t)
{
    tRefCounted::Assign(texture, t);
}

bool tTexture::Create(int xSize, int ySize, int bpp, int alphaDepth, int nMip,
                pddiTextureType textureType,
                pddiTextureUsageHint usageHint)
    {  
        pddiTextureDesc desc;
        desc.SetSizeX(xSize);
        desc.SetSizeY(ySize);
        desc.SetBitDepth(bpp);
        desc.SetAlphaDepth(alphaDepth);
        desc.SetMipMapCount(nMip);
        desc.SetType(textureType);
        desc.SetUsage(usageHint);
        texture = p3d::device->NewTexture(&desc);

        if(!texture)
        {
            return false;
        }

        texture->AddRef();
        return true;
    }

bool tTexture::CreateVolume(int xSize, int ySize, int zSize, int bpp, int alphaDepth, int nMip,
                        pddiTextureType textureType, 
                        pddiTextureUsageHint usageHint)
    {  
        pddiTextureDesc desc;
        desc.SetSizeX(xSize);
        desc.SetSizeY(ySize);
        desc.SetSizeZ(zSize);
        desc.SetBitDepth(bpp);
        desc.SetAlphaDepth(alphaDepth);
        desc.SetMipMapCount(nMip);
        desc.SetType(textureType);
        desc.SetUsage(usageHint);
        desc.SetVolume(true);
        texture = p3d::device->NewTexture(&desc);

        if(!texture)
        {
            return false;
        }

        texture->AddRef();
        return true;
    }

//-------------------------------------------------------------------
rmt::Randomizer tSetLoader::m_Random( 0x1A30E31E );

tSetLoader::tSetLoader()
{}

tSetLoader::~tSetLoader()
{}

void tSetLoader::SetRandomSeed( unsigned NewSeed )
{
    m_Random.Seed( NewSeed );
}

tLoadStatus tSetLoader::Load( tChunkFile* InFile, tEntityStore* TempLoadingStore )
{
    if( InFile->GetCurrentID() != SRR2::ChunkID::CHUNK_SET )
    {
        return LOAD_ERROR;
    }

    // Go through the set and pick on child at random.
    char name[256];
    InFile->GetPString( name );
    int version = InFile->GetLong();
    int childCount = InFile->GetUChar();
    int childIndex = m_Random.IntRanged( 0, childCount - 1 );
    // Skip some of the children.
    for( int i = 0; i < childIndex; ++i )
    {
        InFile->BeginChunk();
        // Do nothing with the chunk.
        InFile->EndChunk();
    }
    unsigned chunkID = InFile->BeginChunk();
    tChunkHandler* chunkHandler = p3d::loadManager->GetP3DHandler()->GetHandler( chunkID );
    tLoadStatus status = LOAD_ERROR;
    if( chunkHandler )
    {
        chunkHandler->SetNameOverride( name );
        status = chunkHandler->Load( InFile, TempLoadingStore );
    }
    InFile->EndChunk();
    return status;
}

bool tSetLoader::CheckChunkID( unsigned ID )
{
    return ID == SRR2::ChunkID::CHUNK_SET;
}

unsigned int tSetLoader::GetChunkID()
{
	return SRR2::ChunkID::CHUNK_SET;
}

//-------------------------------------------------------------------
static const int TEXTURE_VERSION_V13 = 0;
static const int IMAGE_VERSION_V13 = 0;

static const int TEXTURE_VERSION = 14000;
static const int IMAGE_VERSION = 14000;
static const int VOLUME_IMAGE_VERSION = 14000;

tTextureLoader::tTextureLoader() : tSimpleChunkHandler(Pure3D::Texture::TEXTURE) 
{
    imageFactory = new tImageFactory;
    imageConverter = new tImageConverter;
};

tTextureLoader::~tTextureLoader() 
{
    delete imageFactory;
    delete imageConverter;
};

tEntity* tTextureLoader::LoadObject(tChunkFile* f, tEntityStore* store)
{
    return LoadTexture(f);
}

tTexture* tTextureLoader::LoadTexture(tChunkFile* f)
{
    char name[128];
    f->GetPString(name);

    int version = f->GetLong();
    P3DASSERT(version == TEXTURE_VERSION);   

    int width = f->GetLong();
    int height = f->GetLong();
    int bpp = f->GetLong();
    int alphaDepth = f->GetLong();
    int numMipMaps = f->GetLong();
    numMipMaps = numMipMaps ? numMipMaps - 1 : numMipMaps;
    pddiTextureType textureType = (pddiTextureType)f->GetLong();
    pddiTextureUsageHint usage = (pddiTextureUsageHint)f->GetLong();
    int priority = f->GetLong();

    imageFactory->SetDesiredDepth(bpp);
    imageFactory->SetTextureHints(alphaDepth, numMipMaps, textureType, usage);

    tTexture* texture = NULL;

    int mipmap = 0;
    bool volume = false;
    bool image = false;
    while( (f->ChunksRemaining()) && (mipmap<=numMipMaps) )
    {           
        switch ( f->BeginChunk() )
        {
            case Pure3D::Texture::IMAGE:
            {
                if (!volume) 
                {
                    texture = LoadImage(f, imageFactory, texture, mipmap);
                    volume = false;
                    image = true;
                    mipmap++;
                }
                break;
            }
            case Pure3D::Texture::VOLUME_IMAGE:
            {
                if (!image)
                {
                    texture = LoadVolumeImage(f, imageFactory, texture, mipmap, numMipMaps);
                    volume = true;
                    image = false;
                    mipmap++;
                }
                break;
            }
            default:
                break;    
        }
        f->EndChunk();
    }
    if (texture != NULL)
    {
        texture->SetName(name);
        texture->SetPriority(priority);
#ifdef RAD_WIN32
        if (image && !volume && usage == PDDI_USAGE_STATIC)
        {
            if (auto* glTexture = dynamic_cast<pglTexture*>(texture->GetTexture()))
                ApplyTexturePack(*glTexture, name, f->GetFilename());
        }

        static const bool upscaleWorld = [] {
            const char* setting = SDL_getenv("SRR2_TEXTURE_UPSCALE");
            return setting && std::strcmp(setting, "2") == 0;
        }();
        if (upscaleWorld && image && !volume && !alphaDepth &&
            usage == PDDI_USAGE_STATIC && numMipMaps == 0 && IsWorldTextureArchive(f->GetFilename()))
        {
            if (auto* glTexture = dynamic_cast<pglTexture*>(texture->GetTexture()))
                glTexture->EnableUpscale2x();
        }
#endif
    }
    return texture;
}

tTexture* tTextureLoader::LoadImage(tChunkFile* f, tImageFactory* factory, tTexture* buildTexture, int mipLevel)
{
    if(!factory)
        factory = imageFactory;

    char name[128];
    f->GetPString(name);
    int version = f->GetLong();
    P3DASSERT(version == IMAGE_VERSION);   
    int width = f->GetLong();
    int height = f->GetLong();
    int bpp = f->GetLong();
    bool palettized = f->GetLong() == 1;
    bool alpha = f->GetLong() == 1;
    unsigned format = f->GetLong();

    tTexture* texture = buildTexture;

    while(f->ChunksRemaining())
    {
        switch(f->BeginChunk())
        {
            case Pure3D::Texture::IMAGE_DATA:
            {
                unsigned size = f->GetLong();

                if (texture == NULL)
                {
                    tFile* file = f->BeginInset();
                    texture = factory->ParseAsTexture( file, name, size, (tImageHandler::Format)format);
                    f->EndInset(file);
                }
                else
                {
                    tFile* file = f->BeginInset();
                    factory->ParseIntoTexture(file, texture, (tImageHandler::Format)format, mipLevel);
                    f->EndInset(file);
                }

                break;
            }

            case Pure3D::Texture::IMAGE_FILENAME:
            {
                char fileName[255];
                f->GetPString(fileName);
                if (texture == NULL)
                {
                    texture = factory->LoadAsTexture(fileName, name);
                }
                else
                {
                    factory->LoadIntoTexture(fileName, texture, mipLevel);
                }
                break;
            }

            default:
                break;
        }
        f->EndChunk();
    }

    return texture;
}

tTexture* tTextureLoader::LoadVolumeImage(tChunkFile* f, tImageFactory* factory, tTexture* buildTexture, int mipLevel, int numMipMaps)
{
    if(!factory)
        factory = imageFactory;

    char name[128];
    f->GetPString(name);
    int version = f->GetLong();
    P3DASSERT(version == VOLUME_IMAGE_VERSION);   
    int width = f->GetLong();
    int height = f->GetLong();
    int depth = f->GetLong();
    int bpp = f->GetLong();
    bool palettized = f->GetLong() == 1;
    bool alpha = f->GetLong() == 1;
    unsigned format = f->GetLong();

#ifdef RAD_UWP
    P3DASSERT(depth>0);
    tTexture* texture = buildTexture;
    tImage** images = new tImage*[depth];
    bool autoStore = factory->GetAutoStore();
    factory->SetAutoStore(false);

    int imageNum = 0;

    while(f->ChunksRemaining())
    {
        switch(f->BeginChunk())
        {
            case Pure3D::Texture::IMAGE:
            {
                if (imageNum<depth)
                {              
                    bool found = false;
                    char buf[256];
                    sprintf(buf,"%s_%i",name,imageNum);
                    while((f->ChunksRemaining()) && (!found))
                    {
                        switch(f->BeginChunk())
                        {
                            case Pure3D::Texture::IMAGE_DATA:
                            {
                                unsigned size = f->GetLong();
                                tFile* file = f->BeginInset();
                                images[imageNum] = factory->ParseAsImage(file, buf, (tImageHandler::Format)format);
                                images[imageNum]->AddRef();
                                imageNum++;
                                f->EndInset(file);
                                found = true;
                                break;
                            }

                            case Pure3D::Texture::IMAGE_FILENAME:
                            {
                                char fileName[255];
                                f->GetPString(fileName);
                                images[imageNum] = factory->LoadAsImage(fileName, buf);
                                images[imageNum]->AddRef(); 
                                imageNum++;
                                found = true;
                                break;
                            }

                            default:
                                break;
                        }
                        f->EndChunk();
                    }
                }
                break;
            }
            default:
                break;
        }
        f->EndChunk();
    }

    if (imageNum>0)
    {
        if (texture == NULL)
        {
            texture = imageConverter->ImageToVolumeTexture(images, imageNum, numMipMaps);
        }
        else
        {
            texture = imageConverter->ImageInToVolumeTexture(images, imageNum, texture, mipLevel);
        }
    }

    factory->SetAutoStore(autoStore);

    for (int i = 0; i < imageNum; i++)
    {
        images[i]->Release();
    }

    delete [] images;
    return texture;

#else
    tTexture* texture = buildTexture;
    while(f->ChunksRemaining())
    {
        switch(f->BeginChunk())
        {
            case Pure3D::Texture::IMAGE:
            {
                if (texture==NULL)
                {
                    texture = LoadImage(f, factory, texture, 0);
                }
                break;
            }
            default:
                break;
        }
        f->EndChunk();
    }
    return texture;
#endif
}
