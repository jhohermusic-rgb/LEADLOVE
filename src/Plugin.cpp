#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
using namespace juce;

struct Knob { const char* id; const char* name; float lo, hi, def; int section; };
static const Knob knobs[] = {
 {"in","INPUT",-18,18,0,5}, {"hp","LOW CUT",20,600,150,0}, {"mud","MUD",-9,6,-2,0}, {"pres","PRESENCE",-6,9,2,0}, {"air","AIR",-6,9,3,0},
 {"drive","DRIVE",0,30,8,1}, {"satmix","MIX",0,100,70,1},
 {"thresh","THRESH",-48,0,-18,2}, {"ratio","RATIO",1,12,4,2}, {"attack","ATTACK",0.1f,80,12,2}, {"release","RELEASE",10,500,90,2}, {"cmix","MIX",0,100,80,2},
 {"width","WIDTH",0,100,35,5},
 {"dfb","FEEDBACK",0,85,35,3}, {"dmix","MIX",0,100,18,3}, {"duck","DUCK",0,100,60,3},
 {"rsize","SIZE",0,100,70,4}, {"rdamp","DAMP",0,100,40,4}, {"rmix","MIX",0,100,22,4},
 {"pump","PUMP",0,100,25,5}, {"love","LOVE",0,100,30,6}, {"out","OUTPUT",-18,12,0,5}
};
constexpr int N = (int) std::size(knobs);
static const StringArray satModes {"TAPE","TUBE","HARD"}, times {"1/16","1/8","1/8 D","1/4","1/4 D","1/2"};

struct Preset { const char* name; float v[N]; int mode, time; };
static const Preset presets[] = {
 {"Festival Lead",   {0,150,-2,2,3, 8,70, -18,4,12,90,80, 35, 35,18,60, 70,40,22, 25,30,0}, 0,2},
 {"Matisse Euphoria",{0,180,-3,2.5f,4, 6,60, -20,3,20,120,75, 55, 42,22,70, 85,35,32, 30,45,-1}, 0,3},
 {"KAAZE Aggressive",{0,160,-3,4,3, 18,85, -24,6,5,60,90, 25, 25,12,55, 50,55,14, 40,30,-2}, 2,1},
 {"Dubvision Drive", {0,140,-2,3,2, 14,80, -22,5,8,75,85, 40, 30,15,65, 60,45,18, 35,25,-1}, 1,2},
 {"Garrix Pluck",    {0,200,-2,2,4, 7,60, -18,4,25,70,70, 45, 45,28,75, 65,40,24, 20,35,0}, 0,2},
 {"Breakdown Wide",  {0,220,-3,1,5, 4,50, -16,2.5f,30,200,60, 75, 55,28,50, 95,30,45, 0,50,-2}, 0,4}
};

class LeadLove : public AudioProcessor {
public:
 AudioProcessorValueTreeState state;
 std::atomic<float> peak {0};
 int program = 0;

 LeadLove() : AudioProcessor(BusesProperties().withInput("In",AudioChannelSet::stereo(),true)
   .withOutput("Out",AudioChannelSet::stereo(),true)), state(*this,nullptr,"LeadLove",layout()) {
   for (int i=0;i<N;++i) p[i]=state.getRawParameterValue(knobs[i].id);
 }
 static AudioProcessorValueTreeState::ParameterLayout layout() {
   AudioProcessorValueTreeState::ParameterLayout l;
   for (auto& k : knobs) {
     NormalisableRange<float> r(k.lo,k.hi,0.1f);
     String id(k.id);
     if (id=="hp"||id=="attack"||id=="release") r.setSkewForCentre(std::sqrt(k.lo*k.hi));
     l.add(std::make_unique<AudioParameterFloat>(ParameterID{id,1},String(k.name),r,k.def));
   }
   l.add(std::make_unique<AudioParameterChoice>(ParameterID{"mode",1},"Sat Mode",satModes,0));
   l.add(std::make_unique<AudioParameterChoice>(ParameterID{"time",1},"Delay Time",times,2));
   return l;
 }
 bool isBusesLayoutSupported(const BusesLayout& b) const override {
   auto in=b.getMainInputChannelSet();
   return b.getMainOutputChannelSet()==AudioChannelSet::stereo() && (in==AudioChannelSet::mono()||in==AudioChannelSet::stereo());
 }
 void prepareToPlay(double rate,int block) override {
   sr=rate; maxBlock=jmax(1,block);
   dsp::ProcessSpec spec{sr,(uint32)maxBlock,2};
   update();
   for (auto* f : {&hp,&mud,&pres,&air,&sendHp}) { f->prepare(spec); f->reset(); }
   os.initProcessing((size_t)maxBlock); os.reset();
   satMix.prepare(spec); satMix.setWetLatency(os.getLatencyInSamples());
   setLatencySamples(roundToInt(os.getLatencyInSamples()));
   comp.prepare(spec); comp.reset(); chorus.prepare(spec); chorus.reset();
   delay.setMaximumDelayInSamples((int)(sr*4)); delay.prepare(spec); delay.reset();
   reverb.setSampleRate(sr); reverb.reset();
   dry.setSize(2,maxBlock); dly.setSize(2,maxBlock); rev.setSize(2,maxBlock);
   time.reset(sr,0.15); time.setCurrentAndTargetValue(delaySamples(120));
   env=0; outGain.reset(sr,0.02); inGain.reset(sr,0.02);
 }
 void releaseResources() override {}

 void processBlock(AudioBuffer<float>& buf, MidiBuffer&) override {
   ScopedNoDenormals nd;
   if (getTotalNumInputChannels()==1) buf.copyFrom(1,0,buf,0,0,buf.getNumSamples());
   double bpm=120, ppq=0; bool playing=false;
   if (auto* ph=getPlayHead()) if (auto pos=ph->getPosition()) {
     bpm=pos->getBpm().orFallback(120.0); ppq=pos->getPpqPosition().orFallback(0.0); playing=pos->getIsPlaying(); }
   bpm=jmax(20.0,bpm);
   for (int s=0;s<buf.getNumSamples();s+=maxBlock) {
     int n=jmin(maxBlock,buf.getNumSamples()-s);
     float* ch[2]={buf.getWritePointer(0,s),buf.getWritePointer(1,s)};
     AudioBuffer<float> part(ch,2,n);
     process(part,bpm,ppq+s*bpm/(60.0*sr),playing);
   }
 }
 AudioProcessorEditor* createEditor() override;
 bool hasEditor() const override { return true; }
 const String getName() const override { return "LEAD LOVE"; }
 bool acceptsMidi() const override { return false; }
 bool producesMidi() const override { return false; }
 double getTailLengthSeconds() const override { return 8; }
 int getNumPrograms() override { return (int)std::size(presets); }
 int getCurrentProgram() override { return program; }
 const String getProgramName(int i) override { return presets[i].name; }
 void changeProgramName(int,const String&) override {}
 void setCurrentProgram(int i) override {
   if (!isPositiveAndBelow(i,getNumPrograms()) || i==program) return;
   load(i);
 }
 void load(int i) {
   program=i;
   auto set=[this](const char* id,float v){ auto* q=state.getParameter(id); q->setValueNotifyingHost(q->convertTo0to1(v)); };
   for (int k=0;k<N;++k) set(knobs[k].id,presets[i].v[k]);
   set("mode",(float)presets[i].mode); set("time",(float)presets[i].time);
 }
 void getStateInformation(MemoryBlock& d) override {
   auto tree=state.copyState(); tree.setProperty("program",program,nullptr);
   if (auto x=tree.createXml()) copyXmlToBinary(*x,d);
 }
 void setStateInformation(const void* d,int size) override {
   if (auto x=getXmlFromBinary(d,size)) { auto t=ValueTree::fromXml(*x); program=t.getProperty("program",0); state.replaceState(t); }
 }
private:
 using Filter=dsp::ProcessorDuplicator<dsp::IIR::Filter<float>,dsp::IIR::Coefficients<float>>;
 std::atomic<float>* p[N] {};
 float get(const char* id) const { return state.getRawParameterValue(id)->load(); }
 double sr=44100; int maxBlock=512; float env=0;
 Filter hp,mud,pres,air,sendHp;
 dsp::Oversampling<float> os {2,2,dsp::Oversampling<float>::filterHalfBandPolyphaseIIR,true,true};
 dsp::DryWetMixer<float> satMix {128};
 dsp::Compressor<float> comp; dsp::Chorus<float> chorus;
 dsp::DelayLine<float,dsp::DelayLineInterpolationTypes::Linear> delay;
 Reverb reverb; AudioBuffer<float> dry,dly,rev;
 SmoothedValue<float> time,inGain,outGain;

 float delaySamples(double bpm) const {
   const float beats[]={0.25f,0.5f,0.75f,1,1.5f,2};
   return jmin((float)(sr*3.9),(float)(beats[(int)get("time")]*60.0/bpm*sr));
 }
 float love() const { return p[20]->load()/100.0f; }
 void update() {
   using C=dsp::IIR::ArrayCoefficients<float>;
   *hp.state=C::makeHighPass(sr,p[1]->load(),0.707f);
   *mud.state=C::makePeakFilter(sr,350,1.0f,Decibels::decibelsToGain(p[2]->load()));
   *pres.state=C::makePeakFilter(sr,3200,0.8f,Decibels::decibelsToGain(p[3]->load()));
   *air.state=C::makeHighShelf(sr,10000,0.707f,Decibels::decibelsToGain(p[4]->load()+3*love()));
   *sendHp.state=C::makeHighPass(sr,350,0.707f);
 }
 void process(AudioBuffer<float>& b,double bpm,double ppq,bool playing) {
   const int n=b.getNumSamples(); const float L=love();
   auto v=[this](int i){ return p[i]->load(); };
   update();
   inGain.setTargetValue(Decibels::decibelsToGain(v(0))); inGain.applyGain(b,n);
   dsp::AudioBlock<float> block(b); dsp::ProcessContextReplacing<float> ctx(block);
   hp.process(ctx); mud.process(ctx); pres.process(ctx); air.process(ctx);

   // saturation, 4x oversampled
   satMix.setWetMixProportion(v(6)/100); satMix.pushDrySamples(block);
   auto up=os.processSamplesUp(block);
   const float g=Decibels::decibelsToGain(v(5)+10*L); const int mode=(int)get("mode");
   const float comp_=1.0f/std::sqrt(g);
   for (size_t c=0;c<up.getNumChannels();++c) { auto* d=up.getChannelPointer(c);
     for (size_t i=0;i<up.getNumSamples();++i) { float x=d[i]*g;
       float y = mode==0 ? std::tanh(x) : mode==1 ? std::tanh(x+0.3f)-std::tanh(0.3f) : jlimit(-0.9f,0.9f,x);
       d[i]=y*comp_; } }
   os.processSamplesDown(block); satMix.mixWetSamples(block);

   for (int c=0;c<2;++c) dry.copyFrom(c,0,b,c,0,n);
   comp.setThreshold(v(7)); comp.setRatio(v(8)); comp.setAttack(v(9)); comp.setRelease(v(10));
   comp.process(ctx);
   const float makeup=Decibels::decibelsToGain(-v(7)*(1-1/v(8))*0.5f), cm=v(11)/100;
   for (int c=0;c<2;++c) { b.applyGain(c,0,n,makeup*cm); b.addFrom(c,0,dry,c,0,n,1-cm); }

   chorus.setRate(0.35f); chorus.setDepth(0.25f); chorus.setCentreDelay(9); chorus.setFeedback(0);
   chorus.setMix(jmin(1.0f,v(12)/100+0.3f*L)*0.5f); chorus.process(ctx);

   // ping-pong delay + reverb, high-passed and ducked by the lead
   for (int c=0;c<2;++c) { dly.copyFrom(c,0,b,c,0,n); }
   dsp::AudioBlock<float> send=dsp::AudioBlock<float>(dly).getSubBlock(0,(size_t)n);
   sendHp.process(dsp::ProcessContextReplacing<float>(send));
   for (int c=0;c<2;++c) rev.copyFrom(c,0,dly,c,0,n);
   time.setTargetValue(delaySamples(bpm));
   const float fb=v(13)/100;
   for (int i=0;i<n;++i) {
     const float t=time.getNextValue();
     const float l=delay.popSample(0,t), r=delay.popSample(1,t);
     delay.pushSample(0,0.5f*(dly.getSample(0,i)+dly.getSample(1,i))+r*fb);
     delay.pushSample(1,l*fb);
     dly.setSample(0,i,l); dly.setSample(1,i,r);
   }
   Reverb::Parameters rp; rp.roomSize=v(16)/100*0.95f; rp.damping=v(17)/100; rp.wetLevel=0.33f; rp.dryLevel=0; rp.width=1;
   reverb.setParameters(rp); reverb.processStereo(rev.getWritePointer(0),rev.getWritePointer(1),n);

   const float dm=jmin(1.0f,v(14)/100+0.08f*L), rm=jmin(1.0f,v(18)/100+0.1f*L), duck=v(15)/100, pump=v(19)/100;
   const float atk=std::exp(-1.0f/(0.005f*(float)sr)), rel=std::exp(-1.0f/(0.25f*(float)sr));
   outGain.setTargetValue(Decibels::decibelsToGain(v(21)));
   float top=0;
   for (int i=0;i<n;++i) {
     const float in=jmax(std::abs(b.getSample(0,i)),std::abs(b.getSample(1,i)));
     env=in+(env-in)*(in>env?atk:rel);
     const float dk=1-duck*jmin(1.0f,env*3);
     float pg=1;
     if (playing) { double x=ppq+i*bpm/(60.0*sr); float f=(float)(x-std::floor(x));
       float a= f<0.03f ? f/0.03f : square(1-(f-0.03f)/0.97f); pg=1-pump*a; }
     const float o=outGain.getNextValue();
     for (int c=0;c<2;++c) {
       float y=(b.getSample(c,i)+(dly.getSample(c,i)*dm+rev.getSample(c,i)*rm)*dk)*pg*o;
       if (std::abs(y)>0.8f) y=std::copysign(0.8f+0.19f*std::tanh((std::abs(y)-0.8f)/0.19f),y);
       b.setSample(c,i,y); top=jmax(top,std::abs(y));
     }
   }
   peak=jmax(top,peak.load());
 }
};

struct Look : LookAndFeel_V4 {
 Look() {
   setColour(Slider::textBoxTextColourId,Colour(0xff9a9a9a)); setColour(Slider::textBoxOutlineColourId,Colours::transparentBlack);
   setColour(ComboBox::backgroundColourId,Colour(0xff111111)); setColour(ComboBox::outlineColourId,Colour(0xff333333));
   setColour(PopupMenu::backgroundColourId,Colour(0xff111111)); setColour(PopupMenu::highlightedBackgroundColourId,Colour(0xffff2d55));
 }
 void drawRotarySlider(Graphics& g,int x,int y,int w,int h,float pos,float a0,float a1,Slider& s) override {
   auto r=Rectangle<int>(x,y,w,h).toFloat().reduced(5); float rad=jmin(r.getWidth(),r.getHeight())/2, a=a0+pos*(a1-a0);
   auto c=r.getCentre();
   auto arc=[&](float to,Colour col){ Path path; path.addCentredArc(c.x,c.y,rad,rad,0,a0,to,true); g.setColour(col);
     g.strokePath(path,PathStrokeType(3,PathStrokeType::curved,PathStrokeType::rounded)); };
   arc(a1,Colour(0xff262626)); arc(a,s.getName()=="love"?Colour(0xffff2d55):Colours::white);
   g.setColour(Colour(0xff141414)); g.fillEllipse(Rectangle<float>(rad*1.5f,rad*1.5f).withCentre(c));
   g.setColour(Colours::white); g.drawLine({c.getPointOnCircumference(rad*0.3f,a),c.getPointOnCircumference(rad*0.7f,a)},2);
 }
};

class Editor : public AudioProcessorEditor, Timer {
 LeadLove& proc; Look look;
 Slider s[N]; Label names[N]; ComboBox preset,mode,time;
 std::unique_ptr<AudioProcessorValueTreeState::SliderAttachment> att[N];
 std::unique_ptr<AudioProcessorValueTreeState::ComboBoxAttachment> modeAtt,timeAtt;
 float level=0;
 static Rectangle<int> panel(int i) { return {8+(i%3)*297, 100+(i/3)*238, 290, 230}; }
public:
 Editor(LeadLove& q) : AudioProcessorEditor(q), proc(q) {
   setLookAndFeel(&look);
   int used[7]={};
   for (int i=0;i<N;++i) {
     const auto& k=knobs[i];
     s[i].setSliderStyle(Slider::RotaryHorizontalVerticalDrag); s[i].setName(k.id);
     s[i].setTextBoxStyle(Slider::TextBoxBelow,false,70,15);
     addAndMakeVisible(s[i]); att[i]=std::make_unique<AudioProcessorValueTreeState::SliderAttachment>(proc.state,k.id,s[i]);
     s[i].setDoubleClickReturnValue(true,k.def);
     names[i].setText(k.name,dontSendNotification); names[i].setJustificationType(Justification::centred);
     names[i].setFont(FontOptions(11.0f)); addAndMakeVisible(names[i]);
     if (k.section==6) { s[i].setBounds(790,4,96,88); names[i].setBounds(720,38,70,20); continue; }
     int n=used[k.section]++; auto a=panel(k.section);
     int x=a.getX()+5+(n%3)*93, y=a.getY()+30+(n/3)*98;
     names[i].setBounds(x,y,93,14); s[i].setBounds(x,y+14,93,80);
   }
   for (int i=0;i<proc.getNumPrograms();++i) preset.addItem(proc.getProgramName(i),i+1);
   preset.setSelectedId(proc.program+1,dontSendNotification);
   preset.onChange=[this]{ proc.load(preset.getSelectedId()-1); };
   mode.addItemList(satModes,1); time.addItemList(times,1);
   for (auto* c : {&preset,&mode,&time}) addAndMakeVisible(c);
   modeAtt=std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment>(proc.state,"mode",mode);
   timeAtt=std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment>(proc.state,"time",time);
   preset.setBounds(350,34,220,28);
   mode.setBounds(panel(1).getX()+75,panel(1).getY()+160,140,26);
   time.setBounds(panel(3).getX()+75,panel(3).getY()+160,140,26);
   setSize(900,576); startTimerHz(30);
 }
 ~Editor() override { setLookAndFeel(nullptr); }
 void timerCallback() override { level=jmax(proc.peak.exchange(0),level*0.85f); repaint(0,80,getWidth(),10); }
 void paint(Graphics& g) override {
   g.fillAll(Colour(0xff050505));
   g.setColour(Colours::white); g.setFont(FontOptions(32.0f,Font::bold)); g.drawText("LEAD LOVE",22,22,260,36,Justification::left);
   g.setColour(Colour(0xff777777)); g.setFont(FontOptions(11.0f)); g.drawText("PROGRESSIVE HOUSE LEAD CHAIN",23,56,260,16,Justification::left);
   g.setColour(Colour(0xff1a1a1a)); g.fillRect(22,84,856,3);
   g.setColour(Colour(0xffff2d55)); g.fillRect(22.0f,84.0f,856.0f*jlimit(0.0f,1.0f,level),3.0f);
   const char* titles[]={"EQ","SATURATION","COMPRESSOR","DELAY","REVERB","MASTER"};
   for (int i=0;i<6;++i) { auto a=panel(i);
     g.setColour(Colour(0xff0c0c0c)); g.fillRoundedRectangle(a.toFloat(),8);
     g.setColour(Colours::white); g.setFont(FontOptions(13.0f,Font::bold)); g.drawText(titles[i],a.getX()+12,a.getY()+8,200,18,Justification::left); }
 }
};
AudioProcessorEditor* LeadLove::createEditor() { return new Editor(*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new LeadLove(); }
