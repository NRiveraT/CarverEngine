#include <doctest/doctest.h>
#include <engine/GpuPassMeter.h>
using namespace cave;

TEST_CASE("Finite GPU captures average independent completed samples once")
{
  GpuPassMeter meter;
  GpuTimers::Report sample;
  CHECK_FALSE(meter.Accumulate(sample));
  meter.Publish();
  CHECK(meter.report.frames==0);
  sample.serial=9;
  sample.count=1;
  sample.totalMs=6;
  sample.passes[0]={"Opaque",6};
  CHECK(meter.Accumulate(sample));
  CHECK_FALSE(meter.Accumulate(sample));
  sample.serial++;
  sample.totalMs=4;
  sample.passes[0]={"Fog march",4};
  CHECK(meter.Accumulate(sample));
  meter.Publish();
  REQUIRE(meter.report.frames==2);
  REQUIRE(meter.report.rows==2);
  CHECK(meter.report.total.mean==5);
  CHECK(meter.report.passes[0].mean==3);
  CHECK(meter.report.passes[1].mean==2);
}

TEST_CASE("GPU pass statistics count completed frames and amortize cached passes")
{
  GpuPassMeter meter;
  GpuTimers::Report sample;
  sample.serial=1;
  sample.count=1;
  sample.totalMs=6;
  sample.passes[0]={"Opaque",6};
  meter.Record(sample,10);
  REQUIRE(meter.report.frames==1);
  sample.serial=2;
  sample.count=2;
  sample.totalMs=9;
  sample.passes[1]={"Local shadows",3};
  meter.Record(sample,250);
  meter.Record(sample,250);
  CHECK(meter.report.frames==1);
  sample.serial=3;
  sample.count=1;
  sample.totalMs=4;
  sample.passes[0].ms=4;
  meter.Record(sample,250);
  REQUIRE(meter.report.frames==2);
  REQUIRE(meter.report.rows==2);
  CHECK(meter.report.total.mean==6.5f);
  CHECK(meter.report.total.peak==9);
  CHECK(meter.report.passes[0].mean==5);
  CHECK(meter.report.passes[1].mean==1.5f);
  CHECK(meter.report.passes[1].peak==3);
}
