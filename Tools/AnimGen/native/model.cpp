#define CGLTF_IMPLEMENTATION
#include "model.h"
#include "pending_output.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace model {
Glb::Glb(const fs::path& p):path(p) {
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    if(!file || file.tellg()<20) throw std::runtime_error("Missing or truncated GLB: "+p.string());
    bytes.resize(size_t(file.tellg()));file.seekg(0);file.read(reinterpret_cast<char*>(bytes.data()),bytes.size());
    cgltf_options options{};cgltf_data* data=nullptr;
    if(cgltf_parse(&options,bytes.data(),bytes.size(),&data)!=cgltf_result_success) throw std::runtime_error("Invalid GLB: "+p.string());
    doc.reset(data);
    if(data->file_type!=cgltf_file_type_glb || cgltf_load_buffers(&options,data,nullptr)!=cgltf_result_success || cgltf_validate(data)!=cgltf_result_success)
        throw std::runtime_error("Invalid embedded buffers or glTF structure: "+p.string());
}
const cgltf_accessor* attribute(const cgltf_primitive& p,cgltf_attribute_type attr) {
    for(size_t i=0;i<p.attributes_count;++i) if(p.attributes[i].type==attr&&p.attributes[i].index==0) return p.attributes[i].data;
    return nullptr;
}
Eigen::Vector4d read4(const cgltf_accessor& access,size_t index) {
    if(index>=access.count) throw std::runtime_error("Accessor index outside mesh");
    float value[4]={};
    if(!cgltf_accessor_read_float(&access,index,value,4)) throw std::runtime_error("Unsupported numeric accessor");
    return Eigen::Map<Eigen::Vector4f>(value).cast<double>();
}
using Quat=Eigen::Quaterniond;
static Quat rotation(const Eigen::Vector4d& v){return Quat(v.w(),v.x(),v.y(),v.z()).normalized();}
static Eigen::Vector4d sample(const cgltf_animation_channel& ch,double time) {
    const auto& s=*ch.sampler;
    size_t lo=0,hi=s.input->count;
    while(lo<hi){auto mid=lo+(hi-lo)/2;if(read4(*s.input,mid).x()<=time)lo=mid+1;else hi=mid;}
    size_t a=lo?lo-1:0,b=std::min(lo,s.input->count-1);
    const double dt=read4(*s.input,b).x()-read4(*s.input,a).x();
    const double t=dt>0?std::clamp((time-read4(*s.input,a).x())/dt,0.,1.):0.;
    const bool cubic=s.interpolation==cgltf_interpolation_type_cubic_spline;
    const auto v0=read4(*s.output,cubic?3*a+1:a),v1=read4(*s.output,cubic?3*b+1:b);
    if(a==b || s.interpolation==cgltf_interpolation_type_step)return v0;
    if(cubic){
        const double t2=t*t,t3=t2*t;
        return (2*t3-3*t2+1)*v0+(t3-2*t2+t)*dt*read4(*s.output,3*a+2)+(-2*t3+3*t2)*v1+(t3-t2)*dt*read4(*s.output,3*b);
    }
    if(ch.target_path==cgltf_animation_path_type_rotation)return rotation(v0).slerp(t,rotation(v1)).coeffs();
    return (1.-t)*v0+t*v1;
}
std::vector<M4> transforms(const Glb& glb,const cgltf_animation* animation,double fraction) {
    const auto& d=*glb.doc;
    struct TRS {V3 p,s;Quat q;};
    std::vector<TRS> trs(d.nodes_count);
    for(size_t i=0;i<d.nodes_count;++i) {
        auto& n=d.nodes[i];trs[i]={Eigen::Map<Eigen::Vector3f>(n.translation).cast<double>(),
            Eigen::Map<Eigen::Vector3f>(n.scale).cast<double>(),rotation(Eigen::Map<Eigen::Vector4f>(n.rotation).cast<double>())};
    }
    if(animation){
        double duration=0.;
        for(size_t j=0;j<animation->samplers_count;++j){auto in=animation->samplers[j].input;duration=std::max(duration,read4(*in,in->count-1).x());}
        for(size_t j=0;j<animation->channels_count;++j){
            auto& ch=animation->channels[j];if(!ch.target_node || ch.target_path==cgltf_animation_path_type_weights) continue;
            auto v=sample(ch,fraction*duration);auto& tr=trs[ch.target_node-d.nodes];
            if(ch.target_path==cgltf_animation_path_type_rotation)tr.q=rotation(v);
            if(ch.target_path==cgltf_animation_path_type_translation)tr.p=v.head<3>();
            if(ch.target_path==cgltf_animation_path_type_scale)tr.s=v.head<3>();
        }
    }
    std::vector<M4> result(d.nodes_count);
    std::vector<bool> done(d.nodes_count);
    std::function<void(size_t)> visit=[&](size_t i) {
        if(done[i])return;
        const auto& n=d.nodes[i]; const auto& tr=trs[i];
        M4 m=M4::Identity();
        if(n.has_matrix) m=Eigen::Map<const Eigen::Matrix4f>(n.matrix).cast<double>();
        else{m.topLeftCorner<3,3>()=tr.q.toRotationMatrix()*tr.s.asDiagonal();m.topRightCorner<3,1>()=tr.p;}
        if(n.parent){auto pi=n.parent-d.nodes;visit(pi);m=(result[pi]*m).eval();}
        result[i]=m;done[i]=true;
    };
    for(size_t i=0;i<d.nodes_count;++i)visit(i);
    return result;
}
void inspect(const Glb& glb){
    const auto& d=*glb.doc; auto world=transforms(glb,nullptr,0);
    Eigen::AlignedBox3d bounds;size_t meshes=0,triangles=0;
    for(size_t i=0;i<d.nodes_count;++i){
        auto* m=d.nodes[i].mesh;if(!m)continue;++meshes;
        for(size_t j=0;j<m->primitives_count;++j){
            const auto& p=m->primitives[j];const auto* a=attribute(p,cgltf_attribute_type_position);if(!a)throw std::runtime_error("Missing POSITION");
            for(size_t k=0;k<a->count;++k){auto v=read4(*a,k);v.w()=1.;V3 xyz=(world[i]*v).head<3>();bounds.extend(V3(xyz.x(),-xyz.z(),xyz.y()));}
            auto count=p.indices?p.indices->count:a->count;
            if(p.type==cgltf_primitive_type_triangles)triangles+=count/3;
            if(p.type==cgltf_primitive_type_triangle_fan || p.type==cgltf_primitive_type_triangle_strip)triangles+=count>=3?count-2:0;
        }
    }
    if(!meshes||bounds.isEmpty())throw std::runtime_error("No visible geometry");
    std::cout<<"Model: "<<glb.path.filename().string()<<"\nSize XYZ (m): "<<bounds.sizes().transpose()<<"\nMeshes: "<<meshes<<"; triangles: "<<triangles<<"\n";
    for(size_t i=0;i<d.skins_count;++i)std::cout<<"Rig "<<(d.skins[i].name?d.skins[i].name:"unnamed")<<": "<<d.skins[i].joints_count<<" bones\n";
    std::cout<<"Animations ("<<d.animations_count<<"):";for(size_t i=0;i<d.animations_count;++i)std::cout<<" "<<(d.animations[i].name?d.animations[i].name:"unnamed");
    std::cout<<"\nImages ("<<d.images_count<<"):";for(size_t i=0;i<d.images_count;++i)std::cout<<" "<<(d.images[i].name?d.images[i].name:"embedded");std::cout<<"\n";
}
static void writeFloats(Glb& g,const cgltf_accessor& a,size_t index,const float* vals,size_t n){
    if(a.component_type!=cgltf_component_type_r_32f ||a.is_sparse||!a.buffer_view||a.buffer_view->buffer!=g.doc->buffers||cgltf_num_components(a.type)!=n)throw std::runtime_error("Unsupported writable accessor");
    const auto* addr=static_cast<const unsigned char*>(a.buffer_view->buffer->data)+a.buffer_view->offset+a.offset+a.stride*index;
    if(addr<g.bytes.data()||addr+n*sizeof(float)>g.bytes.data()+g.bytes.size())throw std::runtime_error("Unexpected external geometry buffer");
    std::memcpy(g.bytes.data()+(addr-g.bytes.data()),vals,n*sizeof(float));
}
void repair(Glb& g,const fs::path& dir){
    fs::path dst=dir/g.path.filename();
    if(fs::exists(dst)&&fs::equivalent(g.path,dst))throw std::runtime_error("Choose a different output directory");
    size_t normals=0,weights=0;
    for(size_t m=0;m<g.doc->meshes_count;++m)for(size_t j=0;j<g.doc->meshes[m].primitives_count;++j){
        auto& p=g.doc->meshes[m].primitives[j];
        auto n=attribute(p,cgltf_attribute_type_normal),v=attribute(p,cgltf_attribute_type_position),w=attribute(p,cgltf_attribute_type_weights);
        if(!n||!v||v->count!=n->count||!p.indices||p.type!=cgltf_primitive_type_triangles||p.indices->count%3)throw std::runtime_error("Expected indexed mesh with normals");
        std::vector<V3> verts(v->count),adj(v->count,V3::Zero());
        std::vector<Eigen::Vector3f> ns(n->count);
        std::vector<float> len(n->count);
        std::vector<bool> valid(n->count);
        for(size_t i=0;i<n->count;++i){verts[i]=read4(*v,i).head<3>();ns[i]=read4(*n,i).head<3>().cast<float>();len[i]=ns[i].norm();valid[i]=std::isfinite(len[i])&&len[i]>1.e-10;}
        for(size_t i=0;i<p.indices->count;i+=3){
            const size_t a=cgltf_accessor_read_index(p.indices,i),b=cgltf_accessor_read_index(p.indices,i+1),c=cgltf_accessor_read_index(p.indices,i+2);
            if(std::max({a,b,c})>=verts.size())throw std::runtime_error("Index outside mesh");
            V3 face=(verts[b]-verts[a]).cross(verts[c]-verts[a]);for(size_t ix:{a,b,c})adj[ix]+=face;
        }
        for(size_t i=0;i<n->count;++i){
            Eigen::Vector3f corrected;
            if(!valid[i]){
                V3 face=adj[i];
                if(face.norm()<1.e-10){Eigen::Vector3f same=Eigen::Vector3f::Zero();for(size_t k=0;k<n->count;++k)if(valid[k]&&(verts[k]-verts[i]).cwiseAbs().maxCoeff()<1.e-6)same+=ns[k];face=same.cast<double>();}
                if(!face.allFinite()||face.norm()<1.e-10)throw std::runtime_error("No usable adjacent face normal");
                corrected=face.normalized().cast<float>();
            }else if(std::abs(len[i]-1.f)>1.e-6f)corrected=ns[i]/len[i];else continue;
            writeFloats(g,*n,i,corrected.data(),3);++normals;
        }
        if(w)for(size_t i=0;i<w->count;++i){
            auto values=read4(*w,i);double sum=values.sum();
            if(!values.allFinite()||values.minCoeff()<0||sum<=0)throw std::runtime_error("Invalid skin weights");
            if(std::abs(sum-1.)>1.e-7){Eigen::Vector4f corrected=(values/sum).cast<float>();writeFloats(g,*w,i,corrected.data(),4);++weights;}
        }
    }
    PendingOutput pending(dst);
    std::ofstream f(pending.path(),std::ios::binary);
    f.write(reinterpret_cast<const char*>(g.bytes.data()),g.bytes.size());
    f.close();
    if(!f)throw std::runtime_error("Could not write "+dst.string());
    pending.publish();
    std::cout<<dst.string()<<": corrected "<<normals<<" normals and "<<weights<<" weights\n";
}
}
