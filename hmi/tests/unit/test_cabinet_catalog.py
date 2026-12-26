"""Synthetic exports only. The site files stay outside this tree."""
import importlib.util
import json
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

HMI = Path(__file__).resolve().parents[2]
CAB = HMI / "firmware/components/application/cabinet"
spec = importlib.util.spec_from_file_location("cab_export", HMI / "scripts/cabinet_export.py")
export = importlib.util.module_from_spec(spec)
spec.loader.exec_module(export)


def example():
    return dict(schema="cabinet", version=1, export_date="2026-01-01",
                confirmed_only=True, read_only=True, circuits=[
                    dict(relay="R501", address="S30/O1", slave=30, output=1, floor="Floor",
                         room="Čitaonica", name='Desk "A"', fid="F30", breaker="B30.1",
                         metered=False, ups=False, type="L", warning="Unverified repair.",
                         issue=33, output_rows=[4], search="lamp"),
                    dict(relay="R502", address="S30/O2", slave=30, output=2,
                         scope="address_only", output_rows=[5]),
                    dict(slave=30, output=3, address="S30/O3", spare=True, output_rows=[6]),
                    dict(fid="F33", breaker="B33.1", name="Socket", type="S", metered=True,
                         meter_display=["Ad 011"], meter_terminals={"4": "A", "5": "B"},
                         meter_terminal_7_present=False, output_rows=[8])],
                inputs=[dict(slave=30, input=2, input_row=4, address="S30/I2",
                             name="Switch", relays=["R501","R502"])])


class CabinetExportTests(unittest.TestCase):
    def test_partial_protection(self):
        for field in ("fid","breaker"):
            data=example()
            row=data["circuits"][0]
            row.pop("fid")
            if field=="breaker":
                row.pop("breaker")
            row[field+"_applicable"]=False
            self.assertIn(".no_"+field+"=true",export.generate(data))

    def test_bench_case_excluded_from_live_and_private(self):
        source = (CAB / "cabinet_overview.c").read_text(encoding="utf-8")
        # Keep the actual simulator guards and fixture while skipping target headers.
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "scope.c"
            path.write_text("\n".join(line for line in source.splitlines()
                            if not line.startswith("#include") or "cabinet_bench_relays.inc" in line)
                            + "\n", encoding="utf-8")
            for simulator, private in ((0, 0), (0, 1), (1, 0), (1, 1)):
                with self.subTest(simulator=simulator, private=private):
                    cmd = shlex.split(os.environ.get("CC", "cc")) + [
                        "-E", "-P", "-I", str(CAB), f"-DCONFIG_HMI_DEVELOPMENT_SIMULATOR={simulator}"]
                    if private:
                        cmd.append("-DHMI_CABINET_FILE")
                    output = subprocess.check_output(cmd + [str(path)])
                    expected = bool(simulator and not private)
                    for marker in (b"example_outputs", b"60 relays"):
                        self.assertEqual(marker in output, expected)

    def test_header_matches_confirmed_path(self):
        data = example()
        data["circuits"] = data["circuits"][:1]
        data["inputs"] = []
        header = """
    {"F30", "F30", NULL, NULL, CAB_RCD},
    {"B30.1", "B30.1", NULL, NULL, CAB_BREAKER},
    {"R501", "R501", "Study", "S30/O1", CAB_RELAY},
static const cab_step_t cabinet_confirmed_path_1[] = {
    {"F30", CAB_RCD, CAB_CONFIRMED},
    {"B30.1", CAB_BREAKER, CAB_CONFIRMED},
    {"R501", CAB_RELAY, CAB_CONFIRMED},
};
    {"R501", cabinet_confirmed_path_1, 3, NULL, 0, CAB_CONFIRMED},
    "2026-01-01", CAB_CONFIRMED
"""
        self.assertIn("study", export.generate(data, header))
        for change in (("2026", "2027"), ("S30/O1", "S30/O10"), ("3, NULL", "4, NULL"),
                       ("CAB_RCD, CAB_CONFIRMED", "CAB_LOAD, CAB_CONFIRMED"),
                       ("CAB_RCD, CAB_CONFIRMED", "CAB_RCD, CAB_UNKNOWN")):
            with self.subTest(change=change), self.assertRaises(ValueError):
                export.generate(data, header.replace(*change))

    def test_private_export_only(self):
        with self.assertRaises(ValueError):
            export.write(Path("absent.json"), CAB / "private.inc")

    def test_bad_inventory(self):
        for change in (dict(version=2),dict(read_only=False),dict(confirmed_only=False),
                       dict(circuits=[]),dict(inputs=None),dict(schema="unknown")):
            with self.subTest(change=change), self.assertRaises(ValueError):
                export.generate({**example(),**change})
        for change in (dict(relay="R502"),dict(output=3),dict(address="S30/O2"),
                       dict(name="bad\0"),dict(metered="false"),dict(slave=True),
                       dict(ups=0),dict(name="x"*800),dict(fid='F"\n32'),dict(phase="bogus"),
                       dict(output_rows="4"),dict(issue="x"),dict(meter_terminal_7_present=True),
                       dict(relays=["R501"])):
            data=example()
            data["circuits"][0].update(change)
            with self.subTest(change=change), self.assertRaises(ValueError):
                export.generate(data)
        data=example()
        data["inputs"][0]["relays"]=["R777"]
        with self.assertRaises(ValueError):
            export.generate(data)

    def test_import_and_search(self):
        data=example()
        data["circuits"][0]["phase"]="L2"
        with tempfile.TemporaryDirectory() as tmp:
            out=Path(tmp)/"cabinet_site.inc"
            src=Path(tmp)/"export.json"
            src.write_text(json.dumps(data),encoding="utf-8")
            export.write(src,out)
            self.assertNotIn("turn_on",out.read_text(encoding="utf-8"))
            c=Path(tmp)/"check.c"
            c.write_text(r'''
#undef NDEBUG
#include <assert.h>
#include "cabinet_catalog.h"
#include "cabinet_site.inc"
int main(void){
    assert(site_catalog.count==5);
    const cab_record_t *x=cab_lookup(&site_catalog,"R501");
    assert(x && x->warning && !strcmp(x->name,"Desk \"A\""));
    assert(cab_rank(x,"r501")==2 && cab_rank(x,"R50")==1);
    assert(cab_rank(x,"S30O1")==2 && cab_rank(x,"s30/o1")==2);
    assert(cab_rank(x,"CITAONICA lamp")==1 && cab_rank(x,"čitaonica")==1);
    assert(!cab_rank(x,"not here") && cab_rank(x,"")==1);
    assert(cab_filter(x,CAB_F_WARNING,NULL) && !cab_filter(x,CAB_F_INPUT,NULL));
    assert(!cab_filter(x,CAB_F_ALL,"Other"));
    assert(cab_lookup(&site_catalog,"R502")->address_only);
    assert(cab_lookup(&site_catalog,"S30/O3")->spare);
    const cab_record_t *in=cab_lookup(&site_catalog,"S30/I2");
    assert(in && in->input && in->link_count==2);
    assert(cab_lookup(&site_catalog,"B33.1")->metered==CAB_YES);
    assert(x->metered==CAB_NO && in->metered==CAB_UNSET);
    assert(!cab_lookup(&site_catalog,"unknown"));
    assert(cab_start(33,8,33)==25 && cab_start(0,5,0)==0 && cab_start(6,5,12)==6);
    assert(!strcmp(x->phase,"L2") && cab_rank(x,"L2")==1);
    const cab_record_t *unknown=cab_lookup(&site_catalog,"R502");
    cab_stage_t path[CAB_STAGES];
    assert(cab_supply(unknown,path)==3);
    assert(path[0].icon==CI_PHASE && !path[0].id);
    assert(path[1].icon==CI_RCD && !path[1].id);
    assert(path[2].icon==CI_BREAKER && !path[2].id);
    assert(!cab_filter(unknown,CAB_F_RCD,NULL) && !cab_filter(unknown,CAB_F_BREAKER,NULL));
    assert(!cab_supply(in,path));
    assert(!cab_supply(cab_lookup(&site_catalog,"S30/O3"),path));
    assert(cab_supply(x,path)==3 && !strcmp(path[0].id,"L2"));
    assert(!strcmp(path[1].id,"F30") && !strcmp(path[2].id,"B30.1"));
    assert(cab_supply(cab_lookup(&site_catalog,"B33.1"),path)==4 && path[3].icon==CI_METER);
    cab_record_t peer=*unknown;
    peer.no_fid=true;
    assert(cab_supply(&peer,path)==2 && path[1].icon==CI_BREAKER);
    peer.no_fid=false;peer.no_breaker=true;
    assert(cab_supply(&peer,path)==2 && path[1].icon==CI_RCD);
    peer.no_protection=true;
    assert(cab_supply(&peer,path)==1 && path[0].icon==CI_PHASE);
    peer=*x;peer.voltage="12 V";peer.supply="PS7";peer.meter="M7";
    assert(cab_supply(&peer,path)==5 && path[4].icon==CI_SUPPLY);
    assert(!strcmp(path[4].id,"PS7") && path[3].icon==CI_METER);
    cab_record_t rows[]={*x,*x,*x,*x,*x,*in,*unknown,*x};
    rows[1].relay="R510";rows[1].meter="M2";
    rows[2].breaker="B30.2";rows[2].relay=NULL;
    rows[3].fid="F31";rows[3].breaker="B31.1";rows[3].relay="R511";
    rows[4].phase="L1";rows[4].fid="F32";rows[4].breaker="B32";rows[4].relay="R512";
    rows[7].relay="R513";rows[7].phase=NULL;rows[7].fid=NULL;rows[7].breaker="B33";
    cab_catalog_t cat={.rows=rows,.count=8};
    assert(cab_children(&cat,x,CI_PHASE)==2);
    assert(cab_children(&cat,x,CI_RCD)==2);
    assert(cab_children(&cat,x,CI_BREAKER)==2);
    assert(!cab_children(&cat,unknown,CI_BREAKER));
    cab_scope_t branch={CI_RCD,"F30"};
    assert(cab_under(rows+1,branch) && cab_under(rows+2,branch));
    assert(!cab_under(rows+3,branch) && !cab_under(in,branch) && !cab_under(unknown,branch));
    cab_record_t group=cab_group(&cat,branch);
    assert(group.phase && group.fid && !group.breaker && !group.relay && !group.address);
    group=cab_group(&cat,(cab_scope_t){CI_PHASE,"L2"});
    assert(group.phase && !group.fid && !group.breaker);
    rows[1].phase=NULL;
    assert(!cab_group(&cat,branch).phase);
    return 0;
}
''',encoding="utf-8")
            exe=Path(tmp)/("test.exe" if os.name=="nt" else "test")
            subprocess.run(shlex.split(os.environ.get("CC","cc"))+[
                "-std=c99","-Wall","-Wextra","-Werror","-pedantic","-I",str(CAB),
                str(c),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
