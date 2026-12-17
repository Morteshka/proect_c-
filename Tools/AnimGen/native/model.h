#pragma once
#include <cgltf.h>
#include <Eigen/Geometry>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
namespace model {
namespace fs=std::filesystem;
using V3=Eigen::Vector3d;
using M4=Eigen::Matrix4d;
using Bytes=std::vector<unsigned char>;
struct Glb {
    fs::path path;
    Bytes bytes;
    std::unique_ptr<cgltf_data,decltype(&cgltf_free)> doc{nullptr,cgltf_free};
    explicit Glb(const fs::path&);
};
const cgltf_accessor* attribute(const cgltf_primitive&,cgltf_attribute_type);
Eigen::Vector4d read4(const cgltf_accessor&,size_t index);
std::vector<M4> transforms(const Glb&,const cgltf_animation*,double fraction);
void inspect(const Glb&);
void repair(Glb&,const fs::path& destination);
struct View {double yaw=-35,pitch=22;};
void preview(const fs::path& output,const fs::path& dir,const std::vector<std::string>& models,const std::vector<std::string>& poses,View view);
}
