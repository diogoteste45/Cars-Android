#include "cars/pe.hpp"
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
namespace cars {
namespace {
void require(bool b, const char* msg) { if(!b) throw std::runtime_error(msg); }
u16 le16(std::span<const u8> s, std::size_t p) { require(p<=s.size() && s.size()-p>=2,"PE truncado (u16)"); return u16(s[p] | (u16(s[p+1])<<8)); }
u32 le32(std::span<const u8> s, std::size_t p) { require(p<=s.size() && s.size()-p>=4,"PE truncado (u32)"); return u32(s[p])|(u32(s[p+1])<<8)|(u32(s[p+2])<<16)|(u32(s[p+3])<<24); }
constexpr u64 limit32 = u64{1}<<32;
}
std::string hex(u32 n) { std::ostringstream s; s<<"0x"<<std::uppercase<<std::hex<<std::setw(8)<<std::setfill('0')<<n; return s.str(); }
Pe Pe::load(const std::filesystem::path& path) {
    std::ifstream f(path,std::ios::binary|std::ios::ate); require(bool(f),"Não foi possível abrir o PE");
    auto n=f.tellg(); require(n>=0 && static_cast<u64>(n)<=limit32-1,"Tamanho de arquivo inválido");
    std::vector<u8> b(static_cast<std::size_t>(n)); f.seekg(0); require(bool(f.read(reinterpret_cast<char*>(b.data()),static_cast<std::streamsize>(b.size()))),"Falha ao ler PE"); return parse(std::move(b));
}
Pe Pe::parse(std::vector<u8> bytes) {
    Pe p; p.bytes_=std::move(bytes); std::span<const u8> b=p.bytes_;
    require(le16(b,0)==0x5a4d,"Assinatura MZ inválida"); std::size_t nt=le32(b,0x3c);
    require(nt<=b.size() && b.size()-nt>=24,"Cabeçalho NT truncado");
    require(le32(b,nt)==0x4550,"Assinatura PE inválida"); require(le16(b,nt+4)==0x14c,"Somente PE x86 (I386) é aceito");
    u16 count=le16(b,nt+6), opt_size=le16(b,nt+20); p.dll=(le16(b,nt+22)&0x2000)!=0;
    std::size_t opt=nt+24; require(opt_size>=96 && opt_size<=b.size()-opt,"Cabeçalho opcional inválido"); require(le16(b,opt)==0x10b,"Somente PE32 é aceito");
    p.entry_rva=le32(b,opt+16); p.image_base=le32(b,opt+28); p.image_size=le32(b,opt+56); p.headers_size_=le32(b,opt+60);
    require(p.image_size && u64(p.image_base)+p.image_size<=limit32,"Imagem excede espaço x86");
    require(p.headers_size_ && p.headers_size_<=b.size() && p.headers_size_<=p.image_size,"SizeOfHeaders inválido");
    require(!p.entry_rva || p.entry_rva<p.image_size,"Entry point fora da imagem");
    u32 dirs=le32(b,opt+92); require(dirs<=(opt_size-96u)/8,"Diretórios PE truncados");
    for(u32 i=0;i<std::min(dirs,16u);++i) p.directories[i]={le32(b,opt+96+i*8),le32(b,opt+100+i*8)};
    std::size_t st=opt+opt_size; require(count && count<=96 && st<=p.headers_size_ && std::size_t(count)*40<=p.headers_size_-st,"Tabela de seções inválida");
    for(u16 i=0;i<count;++i) {
        std::size_t x=st+std::size_t(i)*40; std::string name; for(unsigned k=0;k<8 && b[x+k];++k) name+=char(b[x+k]);
        Section s{name,le32(b,x+12),le32(b,x+8),le32(b,x+20),le32(b,x+16),le32(b,x+36)};
        u64 extent=std::max(s.virtual_size,s.raw_size);
        require(!extent || (s.rva>=p.headers_size_ && u64(s.rva)+extent<=p.image_size),"Seção fora da imagem");
        require(!s.raw_size || (s.raw_offset>=p.headers_size_ && u64(s.raw_offset)+s.raw_size<=b.size()),"Dados de seção truncados");
        for(const auto& old:p.sections) { u64 oe=std::max(old.virtual_size,old.raw_size); require(!extent || !oe || u64(s.rva)+extent<=old.rva || u64(old.rva)+oe<=s.rva,"Seções virtuais sobrepostas"); }
        p.sections.push_back(std::move(s));
    }
    p.parse_exports(); p.parse_relocs(); p.parse_imports(); return p;
}
std::optional<u32> Pe::va(u32 r) const { if(r>=image_size) return {}; return image_base+r; }
std::optional<u32> Pe::rva(u32 a) const { if(a<image_base || a-image_base>=image_size) return {}; return a-image_base; }
std::span<const u8> Pe::view(u32 r) const {
    if(r<headers_size_) return std::span(bytes_).subspan(r,headers_size_-r);
    for(const auto& s:sections) if(r>=s.rva && r-s.rva<s.raw_size) return std::span(bytes_).subspan(std::size_t(s.raw_offset)+r-s.rva,s.raw_size-(r-s.rva));
    return {};
}
std::optional<u32> Pe::read32(u32 r) const { auto b=view(r); if(b.size()<4) return {}; return le32(b,0); }
std::span<const u8> Pe::code_view(u32 a) const { auto r=rva(a); if(!r) return {}; for(const auto& s:sections) if(s.executable() && *r>=s.rva && *r-s.rva<s.raw_size) return view(*r); return {}; }
bool Pe::code(u32 a) const { return !code_view(a).empty(); }
std::optional<std::string> Pe::string_at(u32 r) const { auto b=view(r); auto end=std::find(b.begin(),b.end(),0); if(end==b.end()) return {}; return std::string(b.begin(),end); }
void Pe::parse_exports() {
    auto d=directories[0]; if(!d.rva || !d.size) return; auto b=view(d.rva); if(d.size<40 || b.size()<40) { warnings.push_back("Diretório de exports truncado"); return; }
    auto n=le32(b,20); auto table=view(le32(b,28)); if(n>table.size()/4) { warnings.push_back("Tabela de exports truncada"); n=static_cast<u32>(table.size()/4); }
    for(u32 i=0;i<n;++i) { auto r=le32(table,std::size_t(i)*4); if(!r || (r>=d.rva && u64(r)<u64(d.rva)+d.size)) continue; if(auto a=va(r); a && code(*a)) exports.push_back(*a); }
}
void Pe::parse_relocs() {
    auto d=directories[5]; if(!d.rva || !d.size) return; auto b=view(d.rva); if(b.size()<d.size) warnings.push_back("Diretório de relocações truncado"); b=b.first(std::min<std::size_t>(b.size(),d.size));
    for(std::size_t i=0;i<b.size();) { if(b.size()-i<8) { warnings.push_back("Bloco de relocação truncado"); break; } auto page=le32(b,i), size=le32(b,i+4); if(size<8 || size>b.size()-i || size%2) { warnings.push_back("Tamanho de bloco de relocação inválido"); break; }
        for(std::size_t k=i+8;k<i+size;k+=2) { auto v=le16(b,k); if((v>>12)!=3) continue; u64 r=u64(page)+(v&0xfff); if(r>=image_size) { warnings.push_back("Relocação HIGHLOW fora da imagem"); continue; } relocations.push_back(static_cast<u32>(r)); } i+=size;
    }
}
void Pe::parse_imports() {
    if(directories[13].rva) warnings.push_back("Delay imports ainda não analisados");
    auto d=directories[1]; if(!d.rva || !d.size) return; auto b=view(d.rva); if(b.size()<d.size) warnings.push_back("Diretório de imports truncado"); b=b.first(std::min<std::size_t>(b.size(),d.size)); bool terminated=false;
    for(std::size_t i=0;i+20<=b.size();i+=20) { auto oft=le32(b,i), name=le32(b,i+12), ft=le32(b,i+16); if(!oft && !name && !ft && !le32(b,i+4) && !le32(b,i+8)) { terminated=true; break; }
        auto lib=string_at(name); if(!name || !ft || !lib || lib->empty()) { warnings.push_back("Descritor de import inválido"); continue; }
        auto t=view(oft?oft:ft); bool end=false;
        for(std::size_t j=0;j+4<=t.size();j+=4) { auto v=le32(t,j); if(!v) {end=true; break;} u64 slot=u64(ft)+j; if(slot+4>image_size) {warnings.push_back("IAT fora da imagem"); break;} std::string sym;
            if(v&0x80000000u) sym="#"+std::to_string(v&0xffffu); else if(v<=0xfffffffdu) { auto s=string_at(v+2); if(s) sym=*s; }
            if(sym.empty()) { warnings.push_back("Nome de import inválido em "+*lib); continue; } imports.push_back({*va(static_cast<u32>(slot)),*lib,std::move(sym)});
        } if(!end) warnings.push_back("Tabela de thunks sem terminador: "+*lib);
    } if(!terminated) warnings.push_back("Diretório de imports sem terminador");
}
}
