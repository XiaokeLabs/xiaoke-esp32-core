"""Exercise production HTTP installer geometry without network or flash I/O."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]


def function(source,signature):
    start=source.index(signature);brace=source.index('{',start);depth=1;end=brace+1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[start:end]


class InstallGeometryTests(unittest.TestCase):
    def test_real_source_validator_and_protected_destination_are_independent(self):
        source=(ROOT/'main/network/http_client.cpp').read_text()
        production='\n'.join(function(source,signature) for signature in [
            'esp_partition_subtype_t data_subtype(', 'bool valid_table_geometry(',
            'bool recovery_boundaries_match(', 'bool source_table_matches('])
        with tempfile.TemporaryDirectory() as temporary:
            path=Path(temporary)
            stub=(ROOT/'scripts/tests/install_geometry_stubs.hpp').read_text()
            main=r'''
esp_partition_info_t entry(const char* label,uint8_t type,uint8_t subtype,uint32_t offset,uint32_t size){
    esp_partition_info_t result{};result.magic=ESP_PARTITION_MAGIC;result.type=type;result.subtype=subtype;result.pos={offset,size};
    std::strncpy(reinterpret_cast<char*>(result.label),label,15);return result;
}
std::vector<esp_partition_info_t> base(){
    std::vector<esp_partition_info_t> result;
    for(const auto& part:fixed)result.push_back(entry(part.label,part.type,part.subtype,part.address,part.size));return result;
}
bool check_source(const std::vector<esp_partition_info_t>& entries,const ManifestApp& app){
    std::array<uint8_t,4097> raw{};raw.fill(0xff);std::memcpy(raw.data()+1,entries.data(),entries.size()*32);
    return source_table_matches(raw.data()+1,app); // network buffer may be unaligned
}
int main(){
    ManifestApp app{};app.app_source_offset=0x120000;app.app_partition_size=0x2e0000;app.install_partition_count=1;
    auto& data=app.install_partitions[0];std::strcpy(data.type,"data");std::strcpy(data.subtype,"spiffs");std::strcpy(data.label,"assets");
    data.source_offset=0x30000;data.partition_size=0xad000;
    auto source=base();source[3].pos.size=0x10000;
    source.push_back(entry("assets",1,0x82,0x30000,0xf0000));source.push_back(entry("app",0,16,0x120000,0x2e0000));
    assert(check_source(source,app)); // source bookkeeping must not equal live factory size
    auto corrupted=source;corrupted[3].flags=1;assert(!check_source(corrupted,app));
    corrupted=source;corrupted[4].pos.offset=0x20000;assert(!check_source(corrupted,app));
    corrupted=source;corrupted[0].pos.size=0x5000;assert(!check_source(corrupted,app));
    auto target=base();target.push_back(entry("app",0,16,0x180000,0x1d3000));target.push_back(entry("assets",1,0x82,0x353000,0xad000));
    assert(valid_table_geometry(target,physical_flash));assert(recovery_boundaries_match(target));
    corrupted=target;corrupted[3].pos.size=0x10000;assert(!recovery_boundaries_match(corrupted));
    corrupted=target;corrupted[4].pos.offset-=4096;assert(!valid_table_geometry(corrupted,physical_flash));
    corrupted=target;corrupted[5].pos.offset-=4096;assert(!valid_table_geometry(corrupted,physical_flash));
    // A legacy source envelope remains accepted on a compact device.
    physical_flash=0x1000000;source=base();source[3].pos.size=0x200000;
    source.push_back(entry("app",0,16,0x220000,0x600000));source.push_back(entry("assets",1,0x82,0x820000,0x7e0000));
    app.app_source_offset=0x220000;app.app_partition_size=0x600000;data.source_offset=0x820000;
    assert(check_source(source,app));
}
'''
            (path/'test.cc').write_text(stub+production+main)
            subprocess.run([shutil.which('c++'),'-std=c++17','-O1','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-omit-frame-pointer','-I'+str(ROOT/'main/manifest'),
                str(path/'test.cc'),'-o',str(path/'test')],check=True)
            subprocess.run([str(path/'test')],check=True)
