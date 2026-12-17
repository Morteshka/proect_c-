#include "model.h"
#include "numeric_arg.h"
#include "pending_output.h"
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shlwapi.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numbers>
#include <optional>
#include <set>
#include <stdexcept>
using namespace Gdiplus;
namespace model {
namespace {
using Color3=Eigen::Array3d;
struct Atlas{
    int w=0,h=0;std::vector<unsigned> pixels;
    explicit Atlas(const cgltf_image* im){
        if(!im||!im->buffer_view)return;
        const auto& view=*im->buffer_view;
        const auto* bytes=static_cast<const BYTE*>(view.buffer->data)+view.offset;
        IStream* raw=SHCreateMemStream(bytes,UINT(view.size));
        if(!raw)throw std::runtime_error("Cannot open embedded texture stream");
        std::unique_ptr<IStream,void(*)(IStream*)> stream(raw,[](IStream* p){p->Release();});
        Bitmap image(raw); if(image.GetLastStatus()!=Ok)throw std::runtime_error("Cannot decode embedded texture");
        w=image.GetWidth();h=image.GetHeight();pixels.resize(w*h);Rect rect(0,0,w,h);BitmapData lock{};
        if(image.LockBits(&rect,ImageLockModeRead,PixelFormat32bppARGB,&lock)!=Ok)throw std::runtime_error("Cannot map texture");
        for(int y=0;y<h;++y)std::memcpy(pixels.data()+y*w,static_cast<BYTE*>(lock.Scan0)+y*lock.Stride,w*4);
        image.UnlockBits(&lock);
    }
    Color3 sample(double u,double v) const{
        if(!w)return Color3::Ones();
        unsigned rgb=pixels[std::clamp(int(v*h),0,h-1)*w+std::clamp(int(u*w),0,w-1)];
        return Color3((rgb>>16)&255,(rgb>>8)&255,rgb&255)/255.;
    }
};
static bool hidden(const std::string& model,const char* raw,bool tool) {
    std::string bone=raw?raw:"";auto cls=model.substr(model.rfind('_')+1);
    if(model.find("Infected")!=std::string::npos)return bone==(tool?"weapon_r":"tool_r");
    for(const char* role:{"soldier","officer","medic","engineer","banner","trapper","shield"}){
        if(bone=="G_"+std::string(role))return true;
        if(role!=cls&&(bone=="H_"+std::string(role)||bone=="C_"+std::string(role)||bone=="P_"+std::string(role)))return true;
    }
    if(bone=="A_medic")return cls!="medic";
    if(bone=="TL_officer"||bone=="TR_officer")return cls!="officer";
    if(bone=="tool_r")return !tool;
    if(bone=="rifle_r")return tool||(cls!="soldier"&&cls!="medic"&&cls!="engineer");
    if(bone=="shotgun_r")return tool||cls!="trapper";
    if(bone=="pistol_r")return tool||(cls!="shield"&&cls!="officer");
    if(bone=="halberd_r")return tool||cls!="banner";
    if(bone=="shield_l"||bone=="shield_top"||bone=="shield_bot")return tool||cls!="shield";
    return false;
}
struct Face{std::array<Eigen::Vector2d,3> xy;Color3 rgb;double depth;};
static std::vector<Face> geometry(const Glb& g,const std::string& name,const std::string& clip,double fraction,View view,double& center){
    const cgltf_animation* anim=nullptr;
    for(size_t i=0;i<g.doc->animations_count;++i) if(g.doc->animations[i].name&&clip==g.doc->animations[i].name){anim=&g.doc->animations[i];break;}
    if(!anim && clip!="bind")throw std::runtime_error(name+": no clip "+clip);
    auto world=transforms(g,anim,fraction);double yaw=view.yaw*std::numbers::pi/180,pitch=view.pitch*std::numbers::pi/180;
    V3 fwd(-cos(pitch)*cos(yaw),-cos(pitch)*sin(yaw),-sin(pitch));V3 right=fwd.cross(V3::UnitZ()).normalized(),up=right.cross(fwd),light=V3(.4,.3,.85).normalized();
    std::vector<Face> faces;size_t points=0;center=0;
    for(size_t n=0;n<g.doc->nodes_count;++n){
        auto& node=g.doc->nodes[n];if(!node.mesh)continue;
        std::vector<M4> palette;
        if(node.skin)for(size_t j=0;j<node.skin->joints_count;++j){
            M4 inverse=M4::Identity();
            if(node.skin->inverse_bind_matrices){
                float raw[16];if(!cgltf_accessor_read_float(node.skin->inverse_bind_matrices,j,raw,16))throw std::runtime_error("Invalid inverse bind matrix");
                inverse=Eigen::Map<Eigen::Matrix4f>(raw).cast<double>();
            }
            palette.push_back(world[node.skin->joints[j]-g.doc->nodes]*inverse);
        }
        for(size_t j=0;j<node.mesh->primitives_count;++j){
            const auto& p=node.mesh->primitives[j];if(p.type!=cgltf_primitive_type_triangles)continue;
            const auto *pos=attribute(p,cgltf_attribute_type_position),*uv=attribute(p,cgltf_attribute_type_texcoord),
                *joint=attribute(p,cgltf_attribute_type_joints),*weight=attribute(p,cgltf_attribute_type_weights),*color=attribute(p,cgltf_attribute_type_color);
            const auto* mat=p.material;const cgltf_image* im=nullptr;Color3 factor=Color3::Ones();
            if(mat&&mat->has_pbr_metallic_roughness){
                auto& props=mat->pbr_metallic_roughness;factor=Eigen::Map<const Eigen::Vector3f>(props.base_color_factor).cast<double>().array();
                if(props.base_color_texture.texture)im=props.base_color_texture.texture->image;
            }
            const Atlas atlas(im);
            struct Vertex {V3 point;Eigen::Vector2d uv;Color3 color;bool hide;};
            if(!pos)throw std::runtime_error("Missing mesh positions");
            std::vector<Vertex> verts(pos->count);
            for(size_t k=0;k<pos->count;++k){
                auto p4=read4(*pos,k);p4.w()=1.;Eigen::Vector4d transformed=world[n]*p4;bool invisible=false;
                if(joint&&weight&&!palette.empty()){
                    const auto js=read4(*joint,k),ws=read4(*weight,k);transformed.setZero();
                    for(int slot=0;slot<4;++slot)if(ws[slot]>0){
                        size_t ix=size_t(js[slot]);if(ix>=palette.size())throw std::runtime_error("Joint outside skin");
                        transformed+=ws[slot]*(palette[ix]*p4);
                        if(slot==0&&ws[slot]>.5)invisible=hidden(name,node.skin->joints[ix]->name,clip=="Dig");
                    }
                }
                auto& v=verts[k];v.point=100.*V3(transformed.z(),-transformed.x(),transformed.y());v.hide=invisible;
                v.uv.setZero();if(uv)v.uv=read4(*uv,k).head<2>();
                v.color=Color3::Ones();if(color)v.color=read4(*color,k).head<3>().array();
                center+=right.dot(v.point);++points;
            }
            const size_t count=p.indices?p.indices->count:verts.size();
            for(size_t k=0;k+2<count;k+=3){
                std::array<const Vertex*,3> t;
                for(int c=0;c<3;++c)t[c]=&verts.at(p.indices?cgltf_accessor_read_index(p.indices,k+c):k+c);
                if(t[0]->hide||t[1]->hide||t[2]->hide)continue;
                auto normal=(t[1]->point-t[0]->point).cross(t[2]->point-t[0]->point);double shade=.35+.65*std::abs(normal.dot(light))/(normal.norm()+1.e-9);
                Eigen::Vector2d coord=(t[0]->uv+t[1]->uv+t[2]->uv)/3.;
                Face face;face.rgb=atlas.sample(coord.x(),coord.y())*factor*((t[0]->color+t[1]->color+t[2]->color)/3.).max(0.).min(1.).pow(1./2.4)*shade;
                face.depth=0.;for(int c=0;c<3;++c){face.xy[c]={right.dot(t[c]->point),up.dot(t[c]->point)};face.depth+=fwd.dot(t[c]->point);}
                faces.push_back(face);
            }
        }
    }
    if(!points||faces.empty())throw std::runtime_error("No visible faces for "+name);
    center/=points;std::stable_sort(faces.begin(),faces.end(),[](auto& a,auto& b){return a.depth>b.depth;});return faces;
}
}
void preview(const fs::path& output,const fs::path& dir,const std::vector<std::string>& models,const std::vector<std::string>& poses,View v){
    GdiplusStartupInput input;ULONG_PTR token;if(GdiplusStartup(&token,&input,nullptr)!=Ok)throw std::runtime_error("GDI+ startup failed");
    struct Exit{ULONG_PTR token;~Exit(){GdiplusShutdown(token);}} shutdown{token};
    const int count=int(models.size()*poses.size()),cols=std::min(count,6),rows=(count+cols-1)/cols,w=330,h=412;
    Bitmap chart(w*cols,h*rows,PixelFormat32bppARGB);Graphics g(&chart);g.Clear(Color(255,31,28,31));g.SetSmoothingMode(SmoothingModeNone);
    Font font(L"Segoe UI",12,FontStyleRegular,UnitPixel);SolidBrush white(Color(255,245,245,243));int cell=0;
    double low=-60*std::sin(v.pitch*std::numbers::pi/180)-10,high=200,half=75;
    if(const char* z=std::getenv("PV_ZOOM")) {
        const auto [minimum,maximum]=finitePair(z,"PV_ZOOM");
        low=minimum;high=maximum;
        if(high<=low || !std::isfinite(high-low))throw std::runtime_error("Invalid PV_ZOOM range");
        half=(high-low)*.4;
    }
    if(const char* s=std::getenv("PV_W"))half=finiteNumber(s,"PV_W");
    if(half<=0 || !std::isfinite(2.*half))throw std::runtime_error("Invalid PV_W");
    for(auto& name:models){
        Glb glb(dir/(name+".glb"));
        for(const auto& spec:poses){
            auto colon=spec.rfind(':');if(colon==std::string::npos)throw std::runtime_error("Expected clip:fraction");
            double f=finiteNumber(spec.substr(colon+1),"clip fraction");if(f<0||f>1)throw std::runtime_error("Invalid clip fraction");
            double center;auto faces=geometry(glb,name,spec.substr(0,colon),f,v,center);
            int x=(cell%cols)*w,y=(cell/cols)*h;double scale=std::min((w-10.)/(2.*half),(h-22.)/(high-low));
            double cx=x+w*.5,cy=y+20+(h-22.)*.5+(high+low)*.5*scale;
            g.SetClip(Rect(x,y+20,w,h-20));Pen floor(Color(255,77,71,64),1.);g.DrawLine(&floor,float(x),float(cy),float(x+w),float(cy));
            for(auto& face:faces){
                PointF points[3];for(int k=0;k<3;++k)points[k]=PointF(float(cx+(face.xy[k].x()-center)*scale),float(cy-face.xy[k].y()*scale));
                auto channel=[&](int c){return BYTE(std::clamp(face.rgb[c]*255.,0.,255.));};SolidBrush paint(Color(255,channel(0),channel(1),channel(2)));g.FillPolygon(&paint,points,3);
            }
            g.ResetClip();std::wstring label=fs::path(name+" "+spec).wstring();g.DrawString(label.c_str(),-1,&font,PointF(float(x+7),float(y+1)),&white);++cell;
        }
    }
    CLSID png{};if(FAILED(CLSIDFromString(L"{557CF406-1A04-11D3-9A73-0000F81EF32E}",&png)))throw std::runtime_error("PNG encoder unavailable");
    PendingOutput pending(output);
    if(chart.Save(pending.path().c_str(),&png)!=Ok)throw std::runtime_error("Cannot write preview PNG");
    pending.publish();
}
}
