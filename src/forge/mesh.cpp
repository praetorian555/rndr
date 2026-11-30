#include "rndr/forge/mesh.hpp"

#include "rndr/log.hpp"

#if defined(RNDR_ASSIMP)
#include "assimp/cimport.h"
#include "assimp/postprocess.h"
#include "assimp/scene.h"

#include "opal/container/array-view.h"
#include "opal/paths.h"
#include "opal/scope-guard.h"

#include "rndr/math.hpp"
#endif

Rndr::ErrorCode Rndr::Forge::LoadMesh(const Opal::StringUtf8& file_path, Mesh& out_mesh)
{
#if !defined(RNDR_ASSIMP)
    (void)file_path;
    (void)out_mesh;
    RNDR_LOG_ERROR("Forge: LoadMesh needs assimp; rebuild with RNDR_ASSIMP=ON");
    return ErrorCode::FeatureNotSupported;
#else
    constexpr u32 k_ai_process_flags = aiProcess_JoinIdenticalVertices | aiProcess_Triangulate | aiProcess_GenSmoothNormals |
                                       aiProcess_LimitBoneWeights | aiProcess_SplitLargeMeshes | aiProcess_ImproveCacheLocality |
                                       aiProcess_RemoveRedundantMaterials | aiProcess_FindDegenerates | aiProcess_FindInvalidData |
                                       aiProcess_GenUVCoords | aiProcess_CalcTangentSpace;
    const aiScene* scene = aiImportFile(*file_path, k_ai_process_flags);
    if (scene == nullptr)
    {
        RNDR_LOG_ERROR("Forge: the mesh file could not be loaded or holds no mesh: {}", file_path.GetData());
        return ErrorCode::FileNotFound;
    }
    OPAL_DEFER
    {
        aiReleaseImport(scene);
    };
    if (!scene->HasMeshes())
    {
        RNDR_LOG_ERROR("Forge: the mesh file could not be loaded or holds no mesh: {}", file_path.GetData());
        return ErrorCode::FileNotFound;
    }

    const aiMesh* ai_mesh = scene->mMeshes[0];
    if (ai_mesh->mVertices == nullptr)
    {
        RNDR_LOG_ERROR("Forge: the mesh has no position data");
        return ErrorCode::UnsupportedFormat;
    }
    if (ai_mesh->mNormals == nullptr)
    {
        RNDR_LOG_ERROR("Forge: the mesh has no normal data");
        return ErrorCode::UnsupportedFormat;
    }
    if (ai_mesh->mTextureCoords[0] == nullptr)
    {
        RNDR_LOG_ERROR("Forge: the mesh has no UV data");
        return ErrorCode::UnsupportedFormat;
    }

    const Opal::StringViewUtf8 mesh_name = Opal::Paths::GetFileName(file_path);

    OPAL_TRY_LET(out_mesh.name, mesh_name.ToString());
    out_mesh.vertex_size = sizeof(Point3f) + sizeof(Normal3f) + sizeof(Point2f);
    out_mesh.vertex_count = 0;
    out_mesh.index_size = sizeof(u32);
    out_mesh.index_count = 0;
    out_mesh.vertices.Clear();
    out_mesh.indices.Clear();

    for (u32 vertex_idx = 0; vertex_idx < ai_mesh->mNumVertices; ++vertex_idx)
    {
        Point3f position(ai_mesh->mVertices[vertex_idx].x, ai_mesh->mVertices[vertex_idx].y, ai_mesh->mVertices[vertex_idx].z);
        Normal3f normal(ai_mesh->mNormals[vertex_idx].x, ai_mesh->mNormals[vertex_idx].y, ai_mesh->mNormals[vertex_idx].z);
        Point2f uv(ai_mesh->mTextureCoords[0][vertex_idx].x, ai_mesh->mTextureCoords[0][vertex_idx].y);
        OPAL_TRY(out_mesh.vertices.Append(Opal::AsWritableBytes(position)));
        OPAL_TRY(out_mesh.vertices.Append(Opal::AsWritableBytes(normal)));
        OPAL_TRY(out_mesh.vertices.Append(Opal::AsWritableBytes(uv)));
        ++out_mesh.vertex_count;
    }

    for (u32 face_idx = 0; face_idx < ai_mesh->mNumFaces; ++face_idx)
    {
        const aiFace& face = ai_mesh->mFaces[face_idx];
        if (face.mNumIndices != 3)
        {
            continue;
        }
        for (u32 index_idx = 0; index_idx < face.mNumIndices; ++index_idx)
        {
            OPAL_TRY(out_mesh.indices.Append(Opal::AsWritableBytes<u32>(face.mIndices[index_idx])));
            ++out_mesh.index_count;
        }
    }

    return ErrorCode::Success;
#endif
}