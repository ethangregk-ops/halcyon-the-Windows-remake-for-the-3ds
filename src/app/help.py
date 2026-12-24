# The app edition's system volume: system/ with a Help that fits it. python3 src/app/help.py SYSTEMDIR OUTDIR
import sys,os,shutil,re
src,out=sys.argv[1],sys.argv[2]; os.makedirs(out,exist_ok=True)
for f in os.listdir(src): shutil.copy(src+'/'+f,out+'/'+f)
t=open(src+'/HELP.TXT',encoding='latin-1',newline='').read(); nl='\r\n' if '\r\n' in t else '\n'; t=t.replace('\r\n','\n')
secs=re.split(r'(?m)^(?=# )',t); gone=('Games','Camera','Sound Recorder','Updates'); keep=[s for s in secs if s[2:].split('\n')[0].strip() not in gone]
assert len(secs)-len(keep)==len(gone); t=''.join(keep)
def line(start,new):                                   # the one line that starts so
    global t; r=re.compile('(?m)^'+re.escape(start)+'.*\n'+('\n?' if new=='' else '')); assert len(r.findall(t))==1,start; t=r.sub(lambda m:new and new+'\n',t)
line('Halcyon is a small desktop that runs directly','This is the app edition of Halcyon, a demo: the same desktop, as a program on the 3DS\'s own system. The two screens are one desktop, and the pointer moves from the bottom of the top screen onto the bottom screen.\n\nNot in it: the Games folder, Camera, Sound Recorder, Halcyon Update, and the scripts of modern web pages. Its files are in /halcyon-app on the SD card (Files shows it as /halcyon); the other Halcyon\'s folder is left alone.')
t=t.replace('(flag a square in Sweeper, go back in lists)','(go back in lists)')
line('HOME       hide','HOME       the HOME Menu; Halcyon waits until you come back')
line('POWER      press','POWER      the 3DS\'s own power screen')
line('Lid        close','Lid        close it: the 3DS sleeps')
line('The Start menu has the main programs, and','The Start menu has the main programs, and two folders: Accessories and Entertainment. Power... goes back to the HOME Menu.')
line('Scripts: some modern pages','Scripts: some modern pages are empty until their scripts (JavaScript) have run. The app edition doesn\'t run those; old pages\' small scripts work.')
line('Start > Power... switches off','Start > Power... goes back to the HOME Menu.')
line('If a program stops answering','If Halcyon stops answering, press HOME and close it from the HOME Menu.')
line('If Halcyon doesn\'t start on a New 3DS','')
line('Windows off the screen','Windows off the screen: maximise and restore the window from the taskbar.')
line('PINBALL.HI',''); 
i=t.index('# Wi-Fi\n'); j=t.index('\n# ',i); t=t[:i]+'# Wi-Fi\nThe 3DS joins Wi-Fi itself for the app edition: choose the network in HOME Menu > System Settings > Internet Settings. Network Neighborhood shows whether you are online.\n'+t[j:]
line('WIFI.CFG',''); line('WIFIMORE.CFG','')
open(out+'/HELP.TXT','w',encoding='latin-1',newline='').write(t.replace('\n',nl))
